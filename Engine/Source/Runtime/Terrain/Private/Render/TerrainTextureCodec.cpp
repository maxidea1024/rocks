// 지형 텍스처의 무손실 압축(Docs/Design/Terrain 9.7.2절 — UE는
// LandscapeTextureStorageProvider.cpp가 같은 몫을 한다).
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>

#include <Compression/Compression.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

namespace {

// 헤더: 종류 u8, mip 수 u8, 저장 방식 u8, 0 u8, 폭 u32, 높이 u32, 내용 byte 수 u32.
constexpr usize TextureCodecHeaderBytes = 16;
constexpr uint8 TextureCodecStored = 0;
constexpr uint8 TextureCodecCompressed = 1;
// Level 9는 거의 더 줄지 않았다(12.5절 측정).
constexpr int32 TextureCodecZstdLevel = 3;

// 전처리한 heightmap의 평면 순서다. 높이는 zigzag 차이의 상위 byte와 하위 byte다.
constexpr usize TextureCodecPlaneHigh = 0;
constexpr usize TextureCodecPlaneLow = 1;
constexpr usize TextureCodecPlaneNormalX = 2;
constexpr usize TextureCodecPlaneNormalY = 3;

// heightmap texel(B, G, R, A)의 byte 자리다(2.4절 규칙 1).
constexpr usize TextureCodecNormalXByte = 0;
constexpr usize TextureCodecHeightLowByte = 1;
constexpr usize TextureCodecHeightHighByte = 2;
constexpr usize TextureCodecNormalYByte = 3;

constexpr uint32 TextureCodecByteBits = 8;
constexpr uint32 TextureCodecWordBits = 16;

// 부호 있는 차이를 작은 값이 작은 번호가 되게 바꾼다(0, −1, 1, −2, … → 0, 1, 2, 3, …). value는
// mod 2^bits의 차이다.
constexpr uint32 TextureCodecZigzag(uint32 value, uint32 bits) noexcept {
    const uint32 mask = (1u << bits) - 1;
    const uint32 sign = (value >> (bits - 1)) & 1u;
    return ((value << 1) ^ (0u - sign)) & mask;
}

// TextureCodecZigzag의 역이다. 결과의 아래 bit만 뜻이 있다.
constexpr uint32 TextureCodecUnzigzag(uint32 value) noexcept {
    return (value >> 1) ^ (0u - (value & 1u));
}

bool TextureCodecValidInfo(const TerrainPackedTextureInfo& info) noexcept {
    constexpr int32 maxMips = 31;
    return (info.kind == TerrainPackedTextureKind::Heightmap ||
            info.kind == TerrainPackedTextureKind::Weightmap) &&
           info.size.x >= 1 && info.size.y >= 1 && info.size.x <= TerrainTextureCodec::MaxSide &&
           info.size.y <= TerrainTextureCodec::MaxSide && info.mipCount >= 1 &&
           info.mipCount <= maxMips && (info.size.x >> (info.mipCount - 1)) >= 1 &&
           (info.size.y >> (info.mipCount - 1)) >= 1;
}

uint32 TextureCodecHeight(const uint8* texel) noexcept {
    return static_cast<uint32>(texel[TextureCodecHeightLowByte]) |
           (static_cast<uint32>(texel[TextureCodecHeightHighByte]) << TextureCodecByteBits);
}

// mip 하나의 차이를 평면에 쓴다. 예측은 왼쪽 + 위 − 왼쪽 위이고 텍스처 밖은 0이다. texels는 이
// mip의 첫 texel, planes는 네 평면에서 이 mip의 첫 자리다.
void TextureCodecEncodeMip(const uint8* texels, usize width, usize height,
                           uint8* const (&planes)[TerrainRenderTexture::BytesPerTexel]) noexcept {
    constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
    usize index = 0;
    for (usize y = 0; y < height; ++y) {
        // 한 행의 "위와의 차이"를 왼쪽 칸의 것과 비교하면 왼쪽 + 위 − 왼쪽 위 예측과 같다.
        uint32 heightLeft = 0;
        uint32 normalXLeft = 0;
        uint32 normalYLeft = 0;
        for (usize x = 0; x < width; ++x, ++index) {
            const uint8* texel = texels + index * texelBytes;
            const uint8* above = y > 0 ? texel - width * texelBytes : nullptr;
            const uint32 heightUp =
                TextureCodecHeight(texel) - (above != nullptr ? TextureCodecHeight(above) : 0);
            const uint32 normalXUp =
                static_cast<uint32>(texel[TextureCodecNormalXByte]) -
                (above != nullptr ? static_cast<uint32>(above[TextureCodecNormalXByte]) : 0);
            const uint32 normalYUp =
                static_cast<uint32>(texel[TextureCodecNormalYByte]) -
                (above != nullptr ? static_cast<uint32>(above[TextureCodecNormalYByte]) : 0);
            const uint32 heightCode =
                TextureCodecZigzag(heightUp - heightLeft, TextureCodecWordBits);
            planes[TextureCodecPlaneHigh][index] =
                static_cast<uint8>(heightCode >> TextureCodecByteBits);
            planes[TextureCodecPlaneLow][index] = static_cast<uint8>(heightCode);
            planes[TextureCodecPlaneNormalX][index] = static_cast<uint8>(
                TextureCodecZigzag(normalXUp - normalXLeft, TextureCodecByteBits));
            planes[TextureCodecPlaneNormalY][index] = static_cast<uint8>(
                TextureCodecZigzag(normalYUp - normalYLeft, TextureCodecByteBits));
            heightLeft = heightUp;
            normalXLeft = normalXUp;
            normalYLeft = normalYUp;
        }
    }
}

// TextureCodecEncodeMip의 역이다.
void TextureCodecDecodeMip(const uint8* const (&planes)[TerrainRenderTexture::BytesPerTexel],
                           usize width, usize height, uint8* texels) noexcept {
    constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
    usize index = 0;
    for (usize y = 0; y < height; ++y) {
        uint32 heightUp = 0;
        uint32 normalXUp = 0;
        uint32 normalYUp = 0;
        for (usize x = 0; x < width; ++x, ++index) {
            uint8* texel = texels + index * texelBytes;
            const uint8* above = y > 0 ? texel - width * texelBytes : nullptr;
            const uint32 heightCode = (static_cast<uint32>(planes[TextureCodecPlaneHigh][index])
                                       << TextureCodecByteBits) |
                                      static_cast<uint32>(planes[TextureCodecPlaneLow][index]);
            heightUp += TextureCodecUnzigzag(heightCode);
            normalXUp += TextureCodecUnzigzag(planes[TextureCodecPlaneNormalX][index]);
            normalYUp += TextureCodecUnzigzag(planes[TextureCodecPlaneNormalY][index]);
            const uint32 value = heightUp + (above != nullptr ? TextureCodecHeight(above) : 0);
            texel[TextureCodecNormalXByte] = static_cast<uint8>(
                normalXUp +
                (above != nullptr ? static_cast<uint32>(above[TextureCodecNormalXByte]) : 0));
            texel[TextureCodecHeightLowByte] = static_cast<uint8>(value);
            texel[TextureCodecHeightHighByte] = static_cast<uint8>(value >> TextureCodecByteBits);
            texel[TextureCodecNormalYByte] = static_cast<uint8>(
                normalYUp +
                (above != nullptr ? static_cast<uint32>(above[TextureCodecNormalYByte]) : 0));
        }
    }
}

// 전처리한 평면 byte를 사슬로 되돌린다. 둘의 크기는 같다.
void TextureCodecDecodeChain(const TerrainPackedTextureInfo& info, Span<const uint8> planes,
                             Array<uint8>& chain) noexcept {
    constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
    const usize texelCount = planes.Size() / texelBytes;
    usize start = 0;
    for (int32 mip = 0; mip < info.mipCount; ++mip) {
        const usize width = static_cast<usize>(info.size.x >> mip);
        const usize height = static_cast<usize>(info.size.y >> mip);
        const uint8* mipPlanes[texelBytes];
        for (usize plane = 0; plane < texelBytes; ++plane) {
            mipPlanes[plane] = planes.Data() + plane * texelCount + start;
        }

        TextureCodecDecodeMip(mipPlanes, width, height, chain.Data() + start * texelBytes);
        start += width * height;
    }
}

// 사슬을 평면 넷으로 바꾼다. 평면 하나는 mip을 이은 texel 수만큼이다.
Result<void> TextureCodecEncodeChain(const TerrainPackedTextureInfo& info, Span<const uint8> chain,
                                     Array<uint8>& planes) noexcept {
    constexpr usize texelBytes = TerrainRenderTexture::BytesPerTexel;
    if (auto sized = planes.TryResize(chain.Size()); !sized) {
        return sized;
    }

    const usize texelCount = chain.Size() / texelBytes;
    usize start = 0;
    for (int32 mip = 0; mip < info.mipCount; ++mip) {
        const usize width = static_cast<usize>(info.size.x >> mip);
        const usize height = static_cast<usize>(info.size.y >> mip);
        uint8* mipPlanes[texelBytes];
        for (usize plane = 0; plane < texelBytes; ++plane) {
            mipPlanes[plane] = planes.Data() + plane * texelCount + start;
        }

        TextureCodecEncodeMip(chain.Data() + start * texelBytes, width, height, mipPlanes);
        start += width * height;
    }

    return Result<void>::Success();
}

// 헤더와 내용이다.
struct TextureCodecParts {
    TerrainPackedTextureInfo info;
    uint8 storage = TextureCodecStored;
    Span<const uint8> payload;
};

Result<TextureCodecParts> TextureCodecRead(Span<const uint8> packed) noexcept {
    using PartsResult = Result<TextureCodecParts>;
    ByteReader reader(packed);
    TextureCodecParts parts;
    parts.info.kind = static_cast<TerrainPackedTextureKind>(reader.ReadU8());
    parts.info.mipCount = reader.ReadU8();
    parts.storage = reader.ReadU8();
    const uint8 reserved = reader.ReadU8();
    const uint32 width = reader.ReadU32LE();
    const uint32 height = reader.ReadU32LE();
    const uint32 payloadBytes = reader.ReadU32LE();
    constexpr uint32 maxSide = static_cast<uint32>(TerrainTextureCodec::MaxSide);
    if (reader.Failed() || reserved != 0 || width > maxSide || height > maxSide) {
        return PartsResult::Failure(ErrorCode::CorruptData);
    }

    parts.info.size = IntVec2(static_cast<int32>(width), static_cast<int32>(height));
    parts.payload = reader.Take(payloadBytes);
    if (!TextureCodecValidInfo(parts.info) || !reader.AtEnd() ||
        (parts.storage != TextureCodecStored && parts.storage != TextureCodecCompressed)) {
        return PartsResult::Failure(ErrorCode::CorruptData);
    }

    const usize chainBytes =
        TerrainRenderTexture::MipChainByteSize(parts.info.size, parts.info.mipCount);
    // 압축해서 줄지 않으면 원본을 적으므로 압축한 내용은 늘 사슬보다 작다.
    const bool sized = parts.storage == TextureCodecStored ? parts.payload.Size() == chainBytes
                                                           : parts.payload.Size() < chainBytes;
    return sized ? PartsResult::Success(parts) : PartsResult::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> TerrainTextureCodec::TryPack(const TerrainPackedTextureInfo& info,
                                          Span<const uint8> chain, Array<uint8>& out) noexcept {
    if (!TextureCodecValidInfo(info) ||
        chain.Size() != TerrainRenderTexture::MipChainByteSize(info.size, info.mipCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = TerrainAllocator();
    Array<uint8> planes(allocator);
    Span<const uint8> source = chain;
    if (info.kind == TerrainPackedTextureKind::Heightmap) {
        if (auto encoded = TextureCodecEncodeChain(info, chain, planes); !encoded) {
            return encoded;
        }

        source = planes.View();
    }

    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, TextureCodecZstdLevel);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    Array<uint8> compressed(allocator);
    if (auto done = TryCompressAppend(settings.Value(), source, compressed); !done) {
        return Result<void>::Failure(done.Error());
    }

    const bool smaller = compressed.Size() < chain.Size();
    const Span<const uint8> payload = smaller ? compressed.View() : chain;
    if (auto reserved =
            out.TryEnsureCapacity(out.Size() + TextureCodecHeaderBytes + payload.Size());
        !reserved) {
        return reserved;
    }

    ByteWriter writer(out);
    writer.WriteU8(static_cast<uint8>(info.kind));
    writer.WriteU8(static_cast<uint8>(info.mipCount));
    writer.WriteU8(smaller ? TextureCodecCompressed : TextureCodecStored);
    writer.WriteU8(0);
    writer.WriteU32LE(static_cast<uint32>(info.size.x));
    writer.WriteU32LE(static_cast<uint32>(info.size.y));
    writer.WriteU32LE(static_cast<uint32>(payload.Size()));
    writer.WriteBytes(payload);
    return writer.Status();
}

Result<TerrainPackedTextureInfo> TerrainTextureCodec::ReadInfo(Span<const uint8> packed) noexcept {
    auto parts = TextureCodecRead(packed);
    return parts ? Result<TerrainPackedTextureInfo>::Success(parts.Value().info)
                 : Result<TerrainPackedTextureInfo>::Failure(parts.Error());
}

Result<void> TerrainTextureCodec::TryUnpack(Span<const uint8> packed,
                                            Array<uint8>& chain) noexcept {
    chain.Clear();
    auto read = TextureCodecRead(packed);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const TextureCodecParts& parts = read.Value();
    if (parts.storage == TextureCodecStored) {
        return chain.TryAppend(parts.payload);
    }

    const usize chainBytes =
        TerrainRenderTexture::MipChainByteSize(parts.info.size, parts.info.mipCount);
    const bool planar = parts.info.kind == TerrainPackedTextureKind::Heightmap;
    Array<uint8> planes(TerrainAllocator());
    Array<uint8>& target = planar ? planes : chain;
    auto written = TryDecompressAppend(CompressionFormat::Zstd, parts.payload, chainBytes, target);
    if (!written || written.Value() != chainBytes) {
        chain.Clear();
        const bool memory = !written && written.Error() == ErrorCode::OutOfMemory;
        return Result<void>::Failure(memory ? ErrorCode::OutOfMemory : ErrorCode::CorruptData);
    }

    if (!planar) {
        return Result<void>::Success();
    }

    if (auto sized = chain.TryResize(chainBytes); !sized) {
        chain.Clear();
        return sized;
    }

    TextureCodecDecodeChain(parts.info, planes.View(), chain);
    return Result<void>::Success();
}

} // namespace rocks

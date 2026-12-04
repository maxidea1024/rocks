#include <RasterCodec/RasterEncode.h>

#include <Compression/Compression.h>
#include <Core/Hash/Crc32.h>

namespace rocks::raster {

namespace {

constexpr uint8 PngSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
// IHDR 색 형식 번호다(PNG 명세 11.2.2).
constexpr uint8 PngColorGray = 0;
constexpr uint8 PngColorGrayAlpha = 4;
constexpr uint8 PngColorRgba = 6;
// 행 필터 None이다.
constexpr uint8 PngFilterNone = 0;
constexpr usize PngChunkOverhead = 12;

Result<void> AppendBe32(Array<uint8>& out, uint32 value) noexcept {
    const uint8 bytes[] = {static_cast<uint8>(value >> 24), static_cast<uint8>(value >> 16),
                           static_cast<uint8>(value >> 8), static_cast<uint8>(value)};
    return out.TryAppend(Span<const uint8>(bytes, 4));
}

// 길이·종류·내용·CRC(종류+내용)를 붙인다.
Result<void> AppendChunk(Array<uint8>& out, const char (&type)[5],
                         Span<const uint8> data) noexcept {
    if (auto reserved = out.TryEnsureCapacity(out.Size() + data.Size() + PngChunkOverhead);
        !reserved) {
        return reserved;
    }

    (void)AppendBe32(out, static_cast<uint32>(data.Size()));
    const usize start = out.Size();
    (void)out.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(type), 4));
    (void)out.TryAppend(data);
    const uint32 crc = Crc32(out.View().Slice(start, data.Size() + 4));
    return AppendBe32(out, crc);
}

uint8 ColorTypeOf(PixelFormat format) noexcept {
    switch (format) {
    case PixelFormat::G8:
    case PixelFormat::G16:
        return PngColorGray;
    case PixelFormat::GA8:
    case PixelFormat::GA16:
        return PngColorGrayAlpha;
    default:
        return PngColorRgba;
    }
}

} // namespace

Result<void> EncodePng(const RasterImage& image, Allocator& allocator, Array<uint8>& out) noexcept {
    const uint32 pixelBytes = PixelBytes(image.format);
    const uint64 rowBytes = uint64{image.width} * pixelBytes;
    if (pixelBytes == 0 || image.width == 0 || image.height == 0 ||
        image.pixels.Size() != rowBytes * image.height) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 필터 바이트를 앞에 둔 행들(16비트는 big-endian으로 뒤집는다)이다.
    Array<uint8> raw(allocator);
    if (auto reserved = raw.TryEnsureCapacity((rowBytes + 1) * image.height); !reserved) {
        return reserved;
    }

    const bool wide = BytesPerChannel(image.format) == 2;
    for (uint32 y = 0; y < image.height; ++y) {
        (void)raw.TryPushBack(PngFilterNone);
        const uint8* row = image.pixels.Data() + rowBytes * y;
        for (uint64 index = 0; index < rowBytes; index += wide ? 2 : 1) {
            if (wide) {
                (void)raw.TryPushBack(row[index + 1]);
                (void)raw.TryPushBack(row[index]);
            } else {
                (void)raw.TryPushBack(row[index]);
            }
        }
    }

    Array<uint8> compressed(allocator);
    auto settings = CompressionSettings::TryDefault(CompressionFormat::Zlib);
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    if (auto packed = TryCompressAppend(settings.Value(), raw.View(), compressed); !packed) {
        return Result<void>::Failure(packed.Error());
    }

    uint8 header[13] = {};
    const uint32 dimensions[] = {image.width, image.height};
    for (usize field = 0; field < 2; ++field) {
        for (usize shift = 0; shift < 4; ++shift) {
            header[field * 4 + shift] = static_cast<uint8>(dimensions[field] >> (24 - 8 * shift));
        }
    }

    header[8] = static_cast<uint8>(BytesPerChannel(image.format) * 8);
    header[9] = ColorTypeOf(image.format);
    if (auto signed_ = out.TryAppend(Span<const uint8>(PngSignature, sizeof(PngSignature)));
        !signed_) {
        return signed_;
    }

    if (auto written = AppendChunk(out, "IHDR", Span<const uint8>(header, sizeof(header)));
        !written) {
        return written;
    }

    if (auto written = AppendChunk(out, "IDAT", compressed.View()); !written) {
        return written;
    }

    return AppendChunk(out, "IEND", Span<const uint8>{});
}

} // namespace rocks::raster

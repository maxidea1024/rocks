// PNG 형식(Docs/Design/Terrain 7.9.5절, 8.10.6절).
#include "TerrainPngFormat.h"

#include "TerrainSampleBytes.h"

#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <RasterCodec/RasterDecode.h>
#include <RasterCodec/RasterEncode.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileMessages.h>

namespace rocks {

namespace {

constexpr StringView PngExtensions[] = {"png"};

constexpr TextLiteral PngHeightDescriptionText =
    Loc("TerrainTools.File.PngDescription", "Heightmap .png files");
constexpr TextLiteral PngHeightNotGrayscaleText =
    Loc("TerrainTools.File.PngNotGrayscale",
        "\"{File}\" is not grayscale. Its red channel is used as the height.");
constexpr TextLiteral PngHeightBitDepthText =
    Loc("TerrainTools.File.PngLowBitDepth",
        "\"{File}\" has {Bits} bits per channel. The terrain may show steps. Use a 16-bit "
        "grayscale file for smooth values.");
constexpr TextLiteral PngWeightDescriptionText =
    Loc("TerrainTools.File.PngWeightDescription", "Layer .png files");
constexpr TextLiteral PngWeightNotGrayscaleText =
    Loc("TerrainTools.File.PngWeightNotGrayscale",
        "\"{File}\" is not grayscale. Its red channel is used as the weight of the layer.");
constexpr TextLiteral PngWeightBitDepthText =
    Loc("TerrainTools.File.PngWeightBitDepth",
        "\"{File}\" has {Bits} bits per channel. Weights are rounded to 8 bits.");
constexpr TextLiteral PngSizeChangedText =
    Loc("TerrainTools.File.PngSizeChanged",
        "\"{File}\" changed while it was being read. Choose the file again.");

constexpr uint8 PngSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
constexpr uint8 PngHeaderName[] = {'I', 'H', 'D', 'R'};

// 서명(8), 첫 chunk의 길이(4)와 이름(4), IHDR의 너비(4), 높이(4), bit 수(1), 색 종류(1)까지다.
constexpr usize PngHeaderNameOffset = 12;
constexpr usize PngWidthOffset = 16;
constexpr usize PngHeightOffset = 20;
constexpr usize PngBitDepthOffset = 24;
constexpr usize PngColorTypeOffset = 25;
constexpr usize PngPrefixBytes = 26;

constexpr uint8 PngGrayscale = 0;

// 압축하지 않은 가장 큰 그림(RGBA16)과 chunk 몫이다.
constexpr uint64 PngMaxBytes =
    static_cast<uint64>(TerrainFileSize::MaxSide) * TerrainFileSize::MaxSide * 8 + (1u << 20);

// 0–255를 0–65535로 편다(255 → 65535).
constexpr uint32 PngWidenScale = 257;

// 값의 타입마다 다른 것이다.
template <class TSample>
struct PngSampleTraits;

template <>
struct PngSampleTraits<uint16> {
    static constexpr const TextLiteral& Description = PngHeightDescriptionText;
    static constexpr const TextLiteral& NotGrayscale = PngHeightNotGrayscaleText;
    static constexpr const TextLiteral& BitDepth = PngHeightBitDepthText;
    static constexpr raster::PixelFormat Format = raster::PixelFormat::G16;

    // 높이의 단계가 거칠어지는지다.
    static constexpr bool LosesBits(int32 bitDepth) noexcept {
        return bitDepth < 16;
    }
    static constexpr uint16 FromByte(uint8 value) noexcept {
        return static_cast<uint16>(value * PngWidenScale);
    }
    static constexpr uint16 FromWord(uint16 value) noexcept {
        return value;
    }
};

template <>
struct PngSampleTraits<uint8> {
    static constexpr const TextLiteral& Description = PngWeightDescriptionText;
    static constexpr const TextLiteral& NotGrayscale = PngWeightNotGrayscaleText;
    static constexpr const TextLiteral& BitDepth = PngWeightBitDepthText;
    static constexpr raster::PixelFormat Format = raster::PixelFormat::G8;

    // 파일의 값이 줄어드는지다. 8 bit보다 낮은 값은 모두 담긴다.
    static constexpr bool LosesBits(int32 bitDepth) noexcept {
        return bitDepth > 8;
    }
    static constexpr uint8 FromByte(uint8 value) noexcept {
        return value;
    }
    static constexpr uint8 FromWord(uint16 value) noexcept {
        return static_cast<uint8>((value + PngWidenScale / 2) / PngWidenScale);
    }
};

struct PngHeader {
    TerrainFileSize size;
    int32 bitDepth = 0;
    uint8 colorType = PngGrayscale;
};

uint32 ReadBigEndian32(const uint8* bytes) noexcept {
    return (static_cast<uint32>(bytes[0]) << 24) | (static_cast<uint32>(bytes[1]) << 16) |
           (static_cast<uint32>(bytes[2]) << 8) | static_cast<uint32>(bytes[3]);
}

bool HasBytes(const uint8* bytes, Span<const uint8> expected) noexcept {
    for (usize index = 0; index < expected.Size(); ++index) {
        if (bytes[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// 그림을 풀지 않고 앞부분만 읽는다. 큰 파일을 고른 때에도 크기가 바로 보인다.
TerrainFileReport ReadPngHeader(platform::FileSystem& files, StringView path,
                                PngHeader& header) noexcept {
    platform::File file;
    if (const platform::FileStatus opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return TerrainFileMessages::ReadFailed(path, FileErrorCode(opened));
    }

    uint64 fileBytes = 0;
    if (const platform::FileStatus sized = file.Size(fileBytes); !sized) {
        return TerrainFileMessages::ReadFailed(path, FileErrorCode(sized));
    }

    if (fileBytes < PngPrefixBytes) {
        return TerrainFileMessages::Corrupt(path);
    }

    uint8 prefix[PngPrefixBytes] = {};
    if (const platform::FileTransfer read = file.ReadExact(prefix, PngPrefixBytes); !read.status) {
        return TerrainFileMessages::ReadFailed(path, FileErrorCode(read.status));
    }

    if (!HasBytes(prefix, PngSignature) || !HasBytes(prefix + PngHeaderNameOffset, PngHeaderName)) {
        return TerrainFileMessages::Corrupt(path);
    }

    const uint32 width = ReadBigEndian32(prefix + PngWidthOffset);
    const uint32 height = ReadBigEndian32(prefix + PngHeightOffset);
    if (width == 0 || height == 0) {
        return TerrainFileMessages::Corrupt(path);
    }

    if (width > static_cast<uint32>(TerrainFileSize::MaxSide) ||
        height > static_cast<uint32>(TerrainFileSize::MaxSide)) {
        return TerrainFileMessages::TooLarge(path);
    }

    header.size = {.width = static_cast<int32>(width), .height = static_cast<int32>(height)};
    header.bitDepth = prefix[PngBitDepthOffset];
    header.colorType = prefix[PngColorTypeOffset];

    return {};
}

// 다르게 읽힌 것을 알린다. UE와 같이 색이 있다는 경고가 먼저다.
template <class TSample>
TerrainFileReport CheckPngHeader(StringView path, const PngHeader& header) noexcept {
    using Traits = PngSampleTraits<TSample>;
    if (header.colorType != PngGrayscale) {
        return TerrainFileReport::Warning(
            Traits::NotGrayscale.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    if (Traits::LosesBits(header.bitDepth)) {
        return TerrainFileReport::Warning(Traits::BitDepth.Format(
            {{"File", TerrainFileMessages::FileName(path)}, {"Bits", header.bitDepth}}));
    }

    return {};
}

} // namespace

template <class TSample>
Text TerrainPngFormat<TSample>::Description() const noexcept {
    return PngSampleTraits<TSample>::Description;
}

template <class TSample>
Span<const StringView> TerrainPngFormat<TSample>::Extensions() const noexcept {
    return PngExtensions;
}

template <class TSample>
TerrainFileReport
TerrainPngFormat<TSample>::ReadSizes(platform::FileSystem& files, StringView path,
                                     Array<TerrainFileSize>& sizes) const noexcept {
    sizes.Clear();
    PngHeader header;
    TerrainFileReport report = ReadPngHeader(files, path, header);
    if (report.IsError()) {
        return report;
    }

    report.Merge(CheckPngHeader<TSample>(path, header));

    if (auto added = sizes.TryPushBack(header.size); !added) {
        return TerrainFileMessages::OutOfMemory();
    }

    return report;
}

template <class TSample>
TerrainFileReport TerrainPngFormat<TSample>::Read(platform::FileSystem& files, StringView path,
                                                  const TerrainFileSize& size,
                                                  Array<TSample>& values) const noexcept {
    values.Clear();
    PngHeader header;
    TerrainFileReport report = ReadPngHeader(files, path, header);
    if (report.IsError()) {
        return report;
    }

    report.Merge(CheckPngHeader<TSample>(path, header));

    Allocator& allocator = TerrainAllocator();
    raster::DecodeResult decoded(allocator);
    {
        // 압축된 byte는 픽셀을 푼 뒤 필요 없으므로 먼저 놓는다.
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (auto read = ReadWholeFile(files, path, PngMaxBytes, bytes, existed); !read) {
            return TerrainFileMessages::ReadFailed(path, read.Error());
        }

        if (!existed) {
            return TerrainFileMessages::NotFound(path);
        }

        const raster::DecodeLimits limits{.maxDimension =
                                              static_cast<uint32>(TerrainFileSize::MaxSide)};
        if (auto png = raster::DecodePng(allocator, bytes.View(), limits, decoded); !png) {
            return TerrainFileMessages::ReadFailed(path, png.Error());
        }
    }

    const raster::RasterImage& image = decoded.image;
    if (image.width != static_cast<uint32>(size.width) ||
        image.height != static_cast<uint32>(size.height)) {
        return TerrainFileReport::Error(
            ErrorCode::InvalidArgument,
            PngSizeChangedText.Format({{"File", TerrainFileMessages::FileName(path)}}));
    }

    if (auto resized = values.TryResize(size.Count()); !resized) {
        return TerrainFileMessages::OutOfMemory();
    }

    using Traits = PngSampleTraits<TSample>;
    // 첫 채널이 회색 그림의 값이고 색 그림의 빨강이다.
    const uint8* source = image.pixels.Data();
    const usize stride = raster::PixelBytes(image.format);
    if (raster::BytesPerChannel(image.format) == sizeof(uint16)) {
        for (usize index = 0; index < values.Size(); ++index, source += stride) {
            values[index] = Traits::FromWord(LittleEndianSample<uint16>(source, 0));
        }
    } else {
        for (usize index = 0; index < values.Size(); ++index, source += stride) {
            values[index] = Traits::FromByte(source[0]);
        }
    }

    return report;
}

template <class TSample>
TerrainFileReport
TerrainPngFormat<TSample>::Encode(StringView path, const TerrainFileSize& size,
                                  Span<const TSample> values,
                                  Array<TerrainEncodedFile>& encoded) const noexcept {
    encoded.Clear();
    Allocator& allocator = TerrainAllocator();
    raster::RasterImage image(allocator);
    image.format = PngSampleTraits<TSample>::Format;
    image.width = static_cast<uint32>(size.width);
    image.height = static_cast<uint32>(size.height);
    TerrainEncodedFile file;
    if (!file.path.TryAssign(path) || !AppendLittleEndianSamples(values, image.pixels)) {
        return TerrainFileMessages::OutOfMemory();
    }

    if (auto png = raster::EncodePng(image, allocator, file.bytes); !png) {
        return TerrainFileMessages::WriteFailed(path, png.Error());
    }

    return encoded.TryPushBack(Move(file)) ? TerrainFileReport{}
                                           : TerrainFileMessages::OutOfMemory();
}

template class TerrainPngFormat<uint16>;
template class TerrainPngFormat<uint8>;

} // namespace rocks

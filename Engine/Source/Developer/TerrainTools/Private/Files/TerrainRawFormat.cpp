// 헤더 없는 형식(Docs/Design/Terrain 7.9.5절, 8.10.6절).
#include "TerrainRawFormat.h"

#include "TerrainSampleBytes.h"

#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileMessages.h>

namespace rocks {

namespace {

constexpr StringView SizeFileExtension = "json";

constexpr TextLiteral RawHeightDescriptionText =
    Loc("TerrainTools.File.RawDescription", "Heightmap .r16/.raw files");
constexpr TextLiteral RawWeightDescriptionText =
    Loc("TerrainTools.File.RawWeightDescription", "Layer .r8/.raw files");
constexpr TextLiteral RawNeedsSizeFileText =
    Loc("TerrainTools.File.RawNeedsSizeFile",
        "\"{File}\" needs a .json file with the same name that gives its width, height and bpp.");
constexpr TextLiteral RawNotSquareText =
    Loc("TerrainTools.File.RawNotSquare",
        "\"{File}\" is not square. Add a .json file with the same name that gives its width, "
        "height and bpp.");
constexpr TextLiteral RawBadSizeFileText =
    Loc("TerrainTools.File.RawBadSizeFile",
        "\"{File}\" must give width, height and bpp as whole numbers.");
constexpr TextLiteral RawWrongBitsText =
    Loc("TerrainTools.File.RawWrongBits",
        "\"{File}\" gives {Bits} bits per pixel. It must be {Needed}.");
constexpr TextLiteral RawWrongBytesText =
    Loc("TerrainTools.File.RawWrongBytes",
        "\"{File}\" has {Bytes} bytes, but {Width} x {Height} at {Bits} bits needs {Needed}.");

constexpr uint64 RawBitsPerByte = 8;
constexpr uint64 SizeFileMaxBytes = 64 * 1024;

// 값의 타입마다 다른 것이다.
template <class TSample>
struct RawSampleTraits;

template <>
struct RawSampleTraits<uint16> {
    static constexpr const TextLiteral& Description = RawHeightDescriptionText;
    // 앞의 것은 정사각형으로 보고 읽어도 되는 확장자다. .raw는 bit 수도 알 수 없다.
    static constexpr StringView Extensions[] = {"r16", "raw"};
};

template <>
struct RawSampleTraits<uint8> {
    static constexpr const TextLiteral& Description = RawWeightDescriptionText;
    static constexpr StringView Extensions[] = {"r8", "raw"};
};

template <class TSample>
constexpr int64 RawBitsPerPixel = static_cast<int64>(sizeof(TSample) * RawBitsPerByte);

template <class TSample>
constexpr uint64 RawMaxBytes =
    static_cast<uint64>(TerrainFileSize::MaxSide) * TerrainFileSize::MaxSide * sizeof(TSample);

// 정수로 적은 수다. 1009.0도 받는다(UE는 실수로 읽는다).
bool ReadWholeNumber(const JsonValue& value, int64& number) noexcept {
    if (!value.IsValid() || !value.IsNumber()) {
        return false;
    }

    if (const auto whole = value.TryGetInt64(); whole) {
        number = whole.Value();
        return true;
    }

    // 이 범위 안의 실수만 int64로 바꿀 수 있다. 더 큰 수는 어차피 크기가 아니다.
    constexpr double Limit = 1.0e9;
    const auto real = value.TryGetDouble();
    if (!real || !(real.Value() >= -Limit && real.Value() <= Limit)) {
        return false;
    }

    number = static_cast<int64>(real.Value());
    return static_cast<double>(number) == real.Value();
}

// 같은 이름의 .json에서 크기를 읽는다. 없으면 found가 거짓이다.
template <class TSample>
TerrainFileReport ReadSizeFile(platform::FileSystem& files, StringView path, bool& found,
                               TerrainFileSize& size) noexcept {
    found = false;
    Allocator& allocator = TerrainAllocator();
    const auto sizePath = Path::SetExtension(allocator, path, SizeFileExtension);
    if (!sizePath) {
        return TerrainFileMessages::ReadFailed(path, sizePath.Error());
    }

    const StringView name = sizePath.Value().View();
    Array<uint8> bytes(allocator);
    if (auto read = ReadWholeFile(files, name, SizeFileMaxBytes, bytes, found); !read) {
        // 수 세 개를 적은 파일이 이렇게 클 수 없다. "그림이 크다"는 까닭은 맞지 않는다.
        return read.Error() == ErrorCode::CapacityExceeded
                   ? TerrainFileMessages::Corrupt(name)
                   : TerrainFileMessages::ReadFailed(name, read.Error());
    }

    if (!found) {
        return {};
    }

    const StringView text(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
    JsonDocument document(allocator);
    if (const JsonError parsed = document.Parse(text); !parsed.Succeeded()) {
        return parsed.code == JsonErrorCode::OutOfMemory ? TerrainFileMessages::OutOfMemory()
                                                         : TerrainFileMessages::Corrupt(name);
    }

    const JsonValue root = document.Root();
    int64 width = 0;
    int64 height = 0;
    int64 bits = 0;
    if (!root.IsObject() || !ReadWholeNumber(root.Find("width"), width) ||
        !ReadWholeNumber(root.Find("height"), height) || !ReadWholeNumber(root.Find("bpp"), bits) ||
        width <= 0 || height <= 0) {
        return TerrainFileReport::Error(
            ErrorCode::InvalidArgument,
            RawBadSizeFileText.Format({{"File", TerrainFileMessages::FileName(name)}}));
    }

    if (bits != RawBitsPerPixel<TSample>) {
        return TerrainFileReport::Error(
            ErrorCode::Unsupported,
            RawWrongBitsText.Format({{"File", TerrainFileMessages::FileName(name)},
                                     {"Bits", bits},
                                     {"Needed", RawBitsPerPixel<TSample>}}));
    }

    if (width > TerrainFileSize::MaxSide || height > TerrainFileSize::MaxSide) {
        return TerrainFileMessages::TooLarge(path);
    }

    size = {.width = static_cast<int32>(width), .height = static_cast<int32>(height)};
    return {};
}

template <class TSample>
TerrainFileReport CheckRawBytes(StringView path, const TerrainFileSize& size,
                                uint64 bytes) noexcept {
    const uint64 needed = static_cast<uint64>(size.Count()) * sizeof(TSample);
    if (bytes == needed) {
        return {};
    }

    return TerrainFileReport::Error(
        ErrorCode::CorruptData,
        RawWrongBytesText.Format({{"File", TerrainFileMessages::FileName(path)},
                                  {"Bytes", bytes},
                                  {"Width", size.width},
                                  {"Height", size.height},
                                  {"Bits", RawBitsPerPixel<TSample>},
                                  {"Needed", needed}}));
}

// count개 정점이 정사각형이면 한 변이다. 아니면 0이다.
int32 SquareSide(uint64 count) noexcept {
    int32 low = 0;
    int32 high = TerrainFileSize::MaxSide;
    while (low < high) {
        const int32 middle = low + (high - low + 1) / 2;
        if (static_cast<uint64>(middle) * static_cast<uint64>(middle) <= count) {
            low = middle;
        } else {
            high = middle - 1;
        }
    }

    return static_cast<uint64>(low) * static_cast<uint64>(low) == count ? low : 0;
}

// path와 같은 이름의 .json에 둘 크기다(ReadSizeFile이 읽는다).
template <class TSample>
Result<void> EncodeSizeFile(StringView path, const TerrainFileSize& size,
                            TerrainEncodedFile& file) noexcept {
    auto sizePath = Path::SetExtension(TerrainAllocator(), path, SizeFileExtension);
    if (!sizePath) {
        return Result<void>::Failure(sizePath.Error());
    }

    file.path = Move(sizePath.Value());
    constexpr usize SizeTextBytes = 128;
    StringBuilder<SizeTextBytes> text(TerrainAllocator());
    JsonWriter writer(text);
    // 도중의 오류는 Finish가 돌려준다.
    (void)writer.BeginObject();
    (void)writer.Key("width");
    (void)writer.Int64(size.width);
    (void)writer.Key("height");
    (void)writer.Int64(size.height);
    (void)writer.Key("bpp");
    (void)writer.Int64(RawBitsPerPixel<TSample>);
    (void)writer.EndObject();
    if (auto finished = writer.Finish(); !finished) {
        return finished;
    }

    const StringView json = text.View();
    return file.bytes.TryAppend(
        Span<const uint8>(reinterpret_cast<const uint8*>(json.Data()), json.ByteCount()));
}

// 크기 없이도 정사각형으로 읽는 확장자인지다.
template <class TSample>
bool IsSquareRawPath(StringView path) noexcept {
    const auto extension = Path::Extension(path);
    return extension &&
           EqualsIgnoringAsciiCase(extension.Value(), RawSampleTraits<TSample>::Extensions[0]);
}

} // namespace

template <class TSample>
Text TerrainRawFormat<TSample>::Description() const noexcept {
    return RawSampleTraits<TSample>::Description;
}

template <class TSample>
Span<const StringView> TerrainRawFormat<TSample>::Extensions() const noexcept {
    return RawSampleTraits<TSample>::Extensions;
}

template <class TSample>
Result<void> TerrainRawFormat<TSample>::Companions(StringView path,
                                                   Array<String>& companions) const noexcept {
    companions.Clear();
    auto sizePath = Path::SetExtension(TerrainAllocator(), path, SizeFileExtension);
    if (!sizePath) {
        return Result<void>::Failure(sizePath.Error());
    }

    return companions.TryPushBack(Move(sizePath.Value()));
}

template <class TSample>
TerrainFileReport
TerrainRawFormat<TSample>::ReadSizes(platform::FileSystem& files, StringView path,
                                     Array<TerrainFileSize>& sizes) const noexcept {
    sizes.Clear();
    platform::FileInfo info;
    if (const platform::FileStatus stated = files.Stat(path.Data(), path.ByteCount(), info);
        !stated) {
        return TerrainFileMessages::ReadFailed(path, FileErrorCode(stated));
    }

    TerrainFileSize size;
    bool found = false;
    if (TerrainFileReport report = ReadSizeFile<TSample>(files, path, found, size);
        report.IsError()) {
        return report;
    }

    if (!found) {
        if (!IsSquareRawPath<TSample>(path)) {
            return TerrainFileReport::Error(
                ErrorCode::NotFound,
                RawNeedsSizeFileText.Format({{"File", TerrainFileMessages::FileName(path)}}));
        }

        if (info.size > RawMaxBytes<TSample>) {
            return TerrainFileMessages::TooLarge(path);
        }

        const int32 side =
            info.size % sizeof(TSample) == 0 ? SquareSide(info.size / sizeof(TSample)) : 0;
        if (side == 0) {
            return TerrainFileReport::Error(
                ErrorCode::InvalidArgument,
                RawNotSquareText.Format({{"File", TerrainFileMessages::FileName(path)}}));
        }

        size = {.width = side, .height = side};
    }

    if (TerrainFileReport report = CheckRawBytes<TSample>(path, size, info.size);
        report.IsError()) {
        return report;
    }

    if (auto added = sizes.TryPushBack(size); !added) {
        return TerrainFileMessages::OutOfMemory();
    }

    return {};
}

template <class TSample>
TerrainFileReport TerrainRawFormat<TSample>::Read(platform::FileSystem& files, StringView path,
                                                  const TerrainFileSize& size,
                                                  Array<TSample>& values) const noexcept {
    values.Clear();
    Array<uint8> bytes(TerrainAllocator());
    bool existed = false;
    if (auto read = ReadWholeFile(files, path, RawMaxBytes<TSample>, bytes, existed); !read) {
        return TerrainFileMessages::ReadFailed(path, read.Error());
    }

    if (!existed) {
        return TerrainFileMessages::NotFound(path);
    }

    if (TerrainFileReport report = CheckRawBytes<TSample>(path, size, bytes.Size());
        report.IsError()) {
        return report;
    }

    if (auto resized = values.TryResize(size.Count()); !resized) {
        return TerrainFileMessages::OutOfMemory();
    }

    for (usize index = 0; index < values.Size(); ++index) {
        values[index] = LittleEndianSample<TSample>(bytes.Data(), index);
    }

    return {};
}

template <class TSample>
TerrainFileReport
TerrainRawFormat<TSample>::Encode(StringView path, const TerrainFileSize& size,
                                  Span<const TSample> values,
                                  Array<TerrainEncodedFile>& encoded) const noexcept {
    encoded.Clear();
    TerrainEncodedFile sizeFile;
    if (auto made = EncodeSizeFile<TSample>(path, size, sizeFile); !made) {
        return TerrainFileMessages::WriteFailed(path, made.Error());
    }

    sizeFile.onlyIfExists = IsSquareRawPath<TSample>(path) && size.width == size.height;
    TerrainEncodedFile file;
    if (!file.path.TryAssign(path) || !AppendLittleEndianSamples(values, file.bytes) ||
        !encoded.TryPushBack(Move(file)) || !encoded.TryPushBack(Move(sizeFile))) {
        encoded.Clear();
        return TerrainFileMessages::OutOfMemory();
    }

    return {};
}

template class TerrainRawFormat<uint16>;
template class TerrainRawFormat<uint8>;

} // namespace rocks

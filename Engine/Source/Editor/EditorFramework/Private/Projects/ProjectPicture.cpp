#include "ProjectPicture.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <RasterCodec/RasterEncode.h>
#include <RasterCodec/RasterResize.h>

namespace rocks::editor {

namespace {

constexpr StringView ProjectPictureExtension = "png";
constexpr StringView ProjectScreenshotDirectory = "Saved";
constexpr StringView ProjectScreenshotFileName = "AutoScreenshot.png";
constexpr usize PictureChannels = 4;

Result<String> ProjectFolderPath(Allocator& allocator, StringView descriptor,
                                 StringView relative) noexcept {
    auto folder = Path::Directory(descriptor);
    if (!folder) {
        return Result<String>::Failure(folder.Error());
    }

    return Path::Combine(allocator, folder.Value(), relative);
}

// path가 일반 파일이면 out을 채우고 참이다.
Result<bool> TakePictureFile(platform::FileSystem& files, StringView path,
                             ProjectPictureFile& out) noexcept {
    platform::FileInfo info;
    if (!files.Stat(path.Data(), path.ByteCount(), info) || info.type != platform::FileType::File) {
        return Result<bool>::Success(false);
    }

    if (auto assigned = out.path.TryAssign(path); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    out.modifiedTicks = info.modifiedTicks;
    out.size = info.size;
    return Result<bool>::Success(true);
}

Result<bool> FindOwnPicture(platform::FileSystem& files, Allocator& allocator,
                            StringView descriptor, ProjectPictureFile& out) noexcept {
    auto own = Path::SetExtension(allocator, descriptor, ProjectPictureExtension);
    if (!own) {
        return Result<bool>::Failure(own.Error());
    }

    return TakePictureFile(files, own.Value().View(), out);
}

// 디코더가 준 형식을 RGBA8로 바꾼다. 16비트 채널은 위 byte만 쓴다(리틀엔디언).
Result<void> ToRgba8(raster::RasterImage& image, Allocator& allocator) noexcept {
    if (image.format == raster::PixelFormat::RGBA8) {
        return Result<void>::Success();
    }

    const usize channels = raster::ChannelCount(image.format);
    const usize channelBytes = raster::BytesPerChannel(image.format);
    if (channels == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = usize{image.width} * image.height;
    raster::RasterImage converted(allocator);
    if (auto sized = converted.pixels.TryResize(count * PictureChannels); !sized) {
        return sized;
    }

    const auto channel = [&image, channelBytes](usize index) noexcept {
        return image.pixels[(index + 1) * channelBytes - 1];
    };
    for (usize pixel = 0; pixel < count; ++pixel) {
        const usize from = pixel * channels;
        const bool gray = channels < PictureChannels;
        uint8* const to = converted.pixels.Data() + pixel * PictureChannels;
        to[0] = channel(from);
        to[1] = gray ? to[0] : channel(from + 1);
        to[2] = gray ? to[0] : channel(from + 2);
        to[3] = channels == 1 ? uint8{255} : channel(from + channels - 1);
    }

    converted.format = raster::PixelFormat::RGBA8;
    converted.width = image.width;
    converted.height = image.height;
    image = Move(converted);
    return Result<void>::Success();
}

} // namespace

Result<void> FindProjectPicture(platform::FileSystem& files, Allocator& allocator,
                                StringView descriptor, ProjectPictureFile& out) noexcept {
    out.path.Clear();
    out.modifiedTicks = 0;
    out.size = 0;
    auto own = FindOwnPicture(files, allocator, descriptor, out);
    if (!own || own.Value()) {
        return own ? Result<void>::Success() : Result<void>::Failure(own.Error());
    }

    auto folder = ProjectFolderPath(allocator, descriptor, ProjectScreenshotDirectory);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    auto screenshot = Path::Combine(allocator, folder.Value().View(), ProjectScreenshotFileName);
    if (!screenshot) {
        return Result<void>::Failure(screenshot.Error());
    }

    auto taken = TakePictureFile(files, screenshot.Value().View(), out);
    return taken ? Result<void>::Success() : Result<void>::Failure(taken.Error());
}

Result<bool> HasOwnProjectPicture(platform::FileSystem& files, Allocator& allocator,
                                  StringView descriptor) noexcept {
    ProjectPictureFile file(allocator);
    return FindOwnPicture(files, allocator, descriptor, file);
}

Result<void> MakeProjectPicture(const raster::RasterImage& image, Allocator& allocator,
                                raster::RasterImage& out) noexcept {
    const raster::RasterRegion square = raster::CenteredSquare(image.width, image.height);
    const uint32 side = square.width < ProjectPictureSize ? square.width : ProjectPictureSize;
    return raster::ShrinkRgba8(image, square, side, side, allocator, out);
}

Result<void> ReadProjectPicture(platform::FileSystem& files, Allocator& allocator, StringView path,
                                raster::RasterImage& out) noexcept {
    Array<uint8> bytes(allocator);
    bool existed = false;
    if (auto read = ReadWholeFile(files, path, ProjectPictureMaxBytes, bytes, existed); !read) {
        return read;
    }

    if (!existed) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    raster::DecodeResult decoded(allocator);
    if (auto parsed = raster::DecodePng(allocator, bytes.View(),
                                        {.maxDimension = ProjectPictureMaxDimension}, decoded);
        !parsed) {
        return parsed;
    }

    if (auto converted = ToRgba8(decoded.image, allocator); !converted) {
        return converted;
    }

    return MakeProjectPicture(decoded.image, allocator, out);
}

Result<void> WriteProjectScreenshot(platform::FileSystem& files, Allocator& allocator,
                                    StringView descriptor, Span<const uint8> rgba, uint32 width,
                                    uint32 height) noexcept {
    if (width == 0 || height == 0 || rgba.Size() != usize{width} * height * PictureChannels) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    raster::RasterImage view(allocator);
    view.format = raster::PixelFormat::RGBA8;
    view.width = width;
    view.height = height;
    if (auto copied = view.pixels.TryAppend(rgba); !copied) {
        return copied;
    }

    // 투명한 화소의 색도 남아야 하므로 줄이기 전에 불투명으로 한다.
    for (usize alpha = PictureChannels - 1; alpha < view.pixels.Size(); alpha += PictureChannels) {
        view.pixels[alpha] = 255;
    }

    raster::RasterImage picture(allocator);
    if (auto made = MakeProjectPicture(view, allocator, picture); !made) {
        return made;
    }

    Array<uint8> png(allocator);
    if (auto encoded = raster::EncodePng(picture, allocator, png); !encoded) {
        return encoded;
    }

    auto folder = ProjectFolderPath(allocator, descriptor, ProjectScreenshotDirectory);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    auto written = WriteFileAtomically(files, allocator, folder.Value().View(),
                                       ProjectScreenshotFileName, png.View());
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

} // namespace rocks::editor

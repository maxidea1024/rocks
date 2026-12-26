#include "PngFile.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <RasterCodec/RasterEncode.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPngFile{"Sandbox.PngFile"};

} // namespace

bool WritePngFile(Allocator& allocator, const char* path, Span<const uint8> pixels, uint32 width,
                  uint32 height) noexcept {
    raster::RasterImage image(allocator);
    image.format = raster::PixelFormat::RGBA8;
    image.width = width;
    image.height = height;
    Array<uint8> png(allocator);
    platform::File file;
    if (!image.pixels.TryAppend(pixels) || !raster::EncodePng(image, allocator, png) ||
        !file.Open(path, platform::FileOpenMode::CreateAlways)) {
        Log::Error(LogPngFile, "The picture could not be encoded or opened: {Path}",
                   StringView(path));
        return false;
    }

    const platform::FileTransfer written = file.WriteAll(png.Data(), png.Size());
    const bool closed = static_cast<bool>(file.Close());
    if (!written.status || written.bytes != png.Size() || !closed) {
        Log::Error(LogPngFile, "The picture could not be written: {Path}", StringView(path));
        return false;
    }

    return true;
}

} // namespace sandbox

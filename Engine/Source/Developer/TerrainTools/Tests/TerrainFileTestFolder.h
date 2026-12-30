#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <RasterCodec/RasterEncode.h>

namespace rocks::terrain_file_test {

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 시험마다 다르다.
struct FileTestFolder {
    FileTestFolder() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-terrainfile-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        rootBytes = text.ByteCount();
        created = static_cast<bool>(Files().MakeDirectory(root, rootBytes));
    }

    ~FileTestFolder() noexcept {
        (void)platform::DeleteDirectoryTree(Files(), root, rootBytes);
    }

    FileTestFolder(const FileTestFolder&) = delete;
    FileTestFolder& operator=(const FileTestFolder&) = delete;

    static platform::FileSystem& Files() noexcept {
        return platform::PhysicalFileSystem();
    }

    // 폴더 안 파일의 경로다. 다음 호출까지 유효하다.
    StringView Path(StringView name) noexcept {
        FixedStringBuilder builder{Span<char>(path)};
        (void)builder.TryAppendFormat("{}/{}", StringView(root, rootBytes), name);
        return StringView(path, builder.ByteCount());
    }

    bool Write(StringView name, Span<const uint8> bytes) noexcept {
        const StringView target = Path(name);
        platform::File file;
        return static_cast<bool>(file.Open(Files(), target.Data(), target.ByteCount(),
                                           platform::FileOpenMode::CreateAlways)) &&
               static_cast<bool>(file.WriteAll(bytes.Data(), bytes.Size()).status) &&
               static_cast<bool>(file.Close());
    }

    bool WriteText(StringView name, StringView text) noexcept {
        return Write(name, {reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()});
    }

    // 값을 little-endian 16 bit로 적는다.
    bool WriteRaw(StringView name, Span<const uint16> heights) noexcept {
        Array<uint8> bytes(allocator);
        for (const uint16 height : heights) {
            if (!bytes.TryPushBack(static_cast<uint8>(height & 0xFF)) ||
                !bytes.TryPushBack(static_cast<uint8>(height >> 8))) {
                return false;
            }
        }

        return Write(name, bytes.View());
    }

    // channels는 픽셀 순서로 놓인 채널 값이다. 8 bit 형식이면 아래 byte만 쓴다.
    bool WritePng(StringView name, raster::PixelFormat format, uint32 width, uint32 height,
                  Span<const uint16> channels) noexcept {
        raster::RasterImage image(allocator);
        image.format = format;
        image.width = width;
        image.height = height;
        const bool isWide = raster::BytesPerChannel(format) == sizeof(uint16);
        for (const uint16 value : channels) {
            if (!image.pixels.TryPushBack(static_cast<uint8>(value & 0xFF)) ||
                (isWide && !image.pixels.TryPushBack(static_cast<uint8>(value >> 8)))) {
                return false;
            }
        }

        Array<uint8> bytes(allocator);
        return raster::EncodePng(image, allocator, bytes) && Write(name, bytes.View());
    }

    SystemAllocator allocator;
    char root[128]{};
    usize rootBytes = 0;
    char path[256]{};
    bool created = false;
};

} // namespace rocks::terrain_file_test

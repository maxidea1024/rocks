#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

namespace rocks::test::terrain_editor::import_support {

// 작업 폴더 아래 가져올 파일을 두는 시험 전용 폴더다(소멸 때 지운다).
struct ImportTestFolder {
    ImportTestFolder() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-terrainimport-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        rootBytes = text.ByteCount();
        created = static_cast<bool>(Files().MakeDirectory(root, rootBytes));
    }

    ~ImportTestFolder() noexcept {
        (void)platform::DeleteDirectoryTree(Files(), root, rootBytes);
    }

    ImportTestFolder(const ImportTestFolder&) = delete;
    ImportTestFolder& operator=(const ImportTestFolder&) = delete;

    static platform::FileSystem& Files() noexcept {
        return platform::PhysicalFileSystem();
    }

    // 폴더 안 파일의 경로다. 다음 호출까지 유효하다.
    StringView Path(StringView name) noexcept {
        FixedStringBuilder builder{Span<char>(path)};
        (void)builder.TryAppendFormat("{}/{}", StringView(root, rootBytes), name);
        return StringView(path, builder.ByteCount());
    }

    void Delete(StringView name) noexcept {
        const StringView target = Path(name);
        (void)Files().Delete(target.Data(), target.ByteCount());
    }

    // 값이 height인 한 변 side 정점의 R16 파일을 쓴다.
    bool WriteHeights(StringView name, int32 side, uint16 height) noexcept {
        const StringView target = Path(name);
        platform::File file;
        if (!file.Open(Files(), target.Data(), target.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        for (int32 index = 0; index < side * side; ++index) {
            if (!file.WriteAll(&height, sizeof(height)).status) {
                return false;
            }
        }

        return static_cast<bool>(file.Close());
    }

    bool WriteText(StringView name, StringView text) noexcept {
        const StringView target = Path(name);
        platform::File file;
        return file.Open(Files(), target.Data(), target.ByteCount(),
                         platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status &&
               static_cast<bool>(file.Close());
    }

    // 0으로 채운 bytes 크기 파일을 쓴다.
    bool Write(StringView name, usize bytes) noexcept {
        const StringView target = Path(name);
        platform::File file;
        if (!file.Open(Files(), target.Data(), target.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        constexpr uint8 Zeros[256]{};
        for (usize written = 0; written < bytes;) {
            const usize left = bytes - written;
            const usize count = left < sizeof(Zeros) ? left : sizeof(Zeros);
            if (!file.WriteAll(Zeros, count).status) {
                return false;
            }

            written += count;
        }

        return static_cast<bool>(file.Close());
    }

    char root[128]{};
    usize rootBytes = 0;
    char path[256]{};
    bool created = false;
};

} // namespace rocks::test::terrain_editor::import_support

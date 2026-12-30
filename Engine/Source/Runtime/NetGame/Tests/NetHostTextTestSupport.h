#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 콘솔 명령의 글과 그것이 남기는 파일을 보는 시험
// 도구다(Docs/Design/GameNetworking 6.42절, 6.57절).
namespace rocks::net::test {

inline bool Has(StringView text, StringView part) noexcept {
    return text.Contains(part, StringComparison::CaseSensitive);
}

// 작업 디렉터리 아래의 폴더다. 소멸할 때 지운다. 시각은 이름에만 쓴다.
struct Folder {
    Folder() noexcept {
        FixedStringBuilder text{Span<char>(path)};
        CHECK(text.TryAppendFormat("rocks-netstates-{}", platform::MonotonicNanoseconds()));
        length = text.ByteCount();
    }

    ~Folder() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path, length);
    }

    StringView View() const noexcept {
        return StringView(path, length);
    }

    // 이름에 part가 든 파일의 수다. 마지막으로 만난 것의 이름을 name에 둔다. 폴더가 없으면 0이다.
    uint32 CountFiles(StringView part, String& name) const noexcept {
        struct Search {
            StringView part;
            String& name;
            uint32 count = 0;
        } search{part, name};
        (void)platform::PhysicalFileSystem().EnumerateDirectory(
            path, length,
            [](const platform::DirectoryEntry& entry, void* context) noexcept {
                auto& self = *static_cast<Search*>(context);
                if (Has(StringView(entry.name, entry.nameBytes), self.part)) {
                    ++self.count;
                    CHECK(self.name.TryAssign(StringView(entry.name, entry.nameBytes)));
                }

                return true;
            },
            &search);
        return search.count;
    }

    char path[96]{};
    usize length = 0;
};

inline void ReadWholeFile(StringView path, StringBuilderBase& out) noexcept {
    char text[256]{};
    FixedStringBuilder name{Span<char>(text)};
    REQUIRE(name.TryAppend(path));
    platform::File file;
    uint64 size = 0;
    REQUIRE((file.Open(text, platform::FileOpenMode::ReadExisting) && file.Size(size)));
    Array<char> bytes(NetAllocator());
    REQUIRE(bytes.TryResize(static_cast<usize>(size)));
    REQUIRE(file.ReadExact(bytes.Data(), bytes.Size()).status);
    CHECK(out.TryAppend(StringView(bytes.Data(), bytes.Size())));
}

} // namespace rocks::net::test

#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

namespace rocks::agent_chat_test {

// 끝나면 지우는 임시 폴더다. 잠금은 진짜 파일에만 걸 수 있다.
struct TestFolder {
    explicit TestFolder(StringView tag) noexcept : root(allocator) {
        char temp[1024];
        usize bytes = 0;
        made = platform::GetStandardDirectory(platform::StandardDirectory::Temporary, temp,
                                              sizeof(temp), bytes) &&
               root.TryAppendFormat("{}/rocks-agent-{}-{}", StringView(temp, bytes), tag,
                                    platform::CurrentProcessId()) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                           root.View().ByteCount());
    }

    ~TestFolder() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root.View().Data(),
                                                root.View().ByteCount()));
        }
    }

    TestFolder(const TestFolder&) = delete;
    TestFolder& operator=(const TestFolder&) = delete;

    // relative의 경로다. 다음 호출까지만 쓴다.
    StringView At(StringView relative) noexcept {
        path.Clear();
        CHECK(path.TryAppendFormat("{}/{}", root.View(), relative));
        return path.View();
    }

    // 없는 폴더는 만든다.
    bool Write(StringView relative, StringView text) noexcept {
        StringView at = At(relative);
        usize folder = at.ByteCount();
        while (folder > 0 && at.Data()[folder - 1] != '/') {
            --folder;
        }

        platform::File file;
        return platform::MakeDirectoryTree(platform::PhysicalFileSystem(), at.Data(), folder - 1) &&
               file.Open(platform::PhysicalFileSystem(), at.Data(), at.ByteCount(),
                         platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    bool Has(StringView relative) noexcept {
        const StringView at = At(relative);
        bool exists = false;
        return platform::PhysicalFileSystem().FileExists(at.Data(), at.ByteCount(), exists) &&
               exists;
    }

    SystemAllocator allocator;
    StringBuilder<> root;
    StringBuilder<> path{allocator};
    bool made = false;
};

} // namespace rocks::agent_chat_test

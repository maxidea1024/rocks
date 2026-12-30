#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Process.h>

// Projects 시험의 임시 폴더다: 만들 때 지금 폴더 아래 고유 이름의 폴더를 만들고, 소멸 때 그 아래를
// 모두 지운다. 스레드: 만든 스레드에서만 쓴다.
namespace rocks::projects_test {

struct ProjectTestTree {
    ProjectTestTree() noexcept {
        FixedStringBuilder text{Span<char>(root)};
        ready = text.TryAppendFormat("rocks-projects-{}-{}", platform::CurrentProcessId(),
                                     platform::MonotonicTicks())
                    .IsOk() &&
                platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root,
                                            text.ByteCount());
        rootBytes = text.ByteCount();
    }

    ~ProjectTestTree() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ProjectTestTree(const ProjectTestTree&) = delete;
    ProjectTestTree& operator=(const ProjectTestTree&) = delete;

    // <root>/<relative> 폴더를 (부모까지) 만든다.
    bool MakeDirectory(StringView relative) const noexcept {
        char path[256];
        FixedStringBuilder pathText{Span<char>(path)};
        return pathText.TryAppendFormat("{}/{}", Root(), relative) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path,
                                           pathText.ByteCount());
    }

    // <root>/<relative> 파일에 text를 쓴다(부모 폴더는 있어야 한다).
    bool Write(StringView relative, StringView text) const noexcept {
        char path[256];
        FixedStringBuilder pathText{Span<char>(path)};
        if (!pathText.TryAppendFormat("{}/{}", Root(), relative) ||
            !pathText.TryAppend(StringView("\0", 1))) {
            return false;
        }

        platform::File file;
        return file.Open(path, platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(text.Data(), text.ByteCount()).status && file.Close();
    }

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    char root[128]{};
    usize rootBytes = 0;
    bool ready = false;
};

} // namespace rocks::projects_test

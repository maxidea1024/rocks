#pragma once

#include <Core/Memory/Allocator.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>
#include <TestSupport/Test.h>

// Tags 시험이 나눠 쓰는 도우미다(Docs/Design/TagDictionary.ko.md TD1).
namespace rocks::tags::tagstest {

// 원천 글자 하나로 사전을 빌드한다. report에 오류 줄이 붙는다.
inline Result<void> TryBuildFromText(Allocator& allocator, StringView text, TagDictionary& out,
                                     StringBuilderBase& report) noexcept {
    TagDictionaryBuilder builder(allocator);
    if (auto added = builder.TryAddText(text, "Main.json5"); !added) {
        return added;
    }

    return builder.TryBuild(out, report);
}

// report의 줄 수다(오류마다 한 줄).
inline usize CountReportLines(StringView report) noexcept {
    usize lines = 0;
    for (const char character : report) {
        if (character == '\n') {
            ++lines;
        }
    }

    return lines;
}

inline bool ReportContains(StringView report, StringView needle) noexcept {
    return report.Contains(needle, StringComparison::CaseSensitive);
}

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct TagScratchDirectory {
    TagScratchDirectory() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-tags-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~TagScratchDirectory() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    // 폴더 안 relative 경로에 text를 쓴다(하위 폴더는 MakeFolder로 먼저 만든다).
    bool Write(StringView relative, StringView text) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        platform::File file;
        if (!file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(text.Data(), text.ByteCount());
        return static_cast<bool>(written.status) && written.bytes == text.ByteCount() &&
               static_cast<bool>(file.Close());
    }

    bool MakeFolder(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        if (!builder.TryAppendFormat("{}/{}", View(), relative)) {
            return false;
        }

        return static_cast<bool>(
            platform::PhysicalFileSystem().MakeDirectory(path, builder.ByteCount()));
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

} // namespace rocks::tags::tagstest

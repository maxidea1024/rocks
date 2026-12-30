#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

// 셸 현지화 시험(번역 파일 거부 알림·게임 미리보기 언어 — Docs/Design/Localization 8.3·8.4절)이
// 나눠 쓰는 도우미다.
namespace rocks::editor::localizationtest {

// 작업 폴더 아래 시험 전용 Localization 루트다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct ShellLocalizationRoot {
    ShellLocalizationRoot() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-shell-localization-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~ShellLocalizationRoot() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    ShellLocalizationRoot(const ShellLocalizationRoot&) = delete;
    ShellLocalizationRoot& operator=(const ShellLocalizationRoot&) = delete;

    StringView View() const noexcept {
        return StringView(root, length);
    }

    // 루트 바로 아래 폴더 하나를 만든다(언어 폴더).
    bool MakeFolder(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        return builder.TryAppendFormat("{}/{}", View(), relative) &&
               static_cast<bool>(
                   platform::PhysicalFileSystem().MakeDirectory(path, builder.ByteCount()));
    }

    // 루트 기준 relative 경로에 bytes를 쓴다(폴더는 MakeFolder로 먼저 만든다).
    bool Write(StringView relative, StringView bytes) const noexcept {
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

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        return static_cast<bool>(written.status) && written.bytes == bytes.ByteCount() &&
               static_cast<bool>(file.Close());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

} // namespace rocks::editor::localizationtest

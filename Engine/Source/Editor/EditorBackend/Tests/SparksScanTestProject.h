#pragma once

#include <cstdio>

#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <TestSupport/Test.h>

// Sparks 원천 훑기·Tryout 판정 시험이 같이 쓰는 프로젝트 폴더다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.93절 f-D1).
namespace rocks::sparks_scan_test {

// 시험 프로젝트 폴더다(현재 폴더 아래 `rocks-sparks-scan-<tag>-<pid>` — 끝나면 지운다).
struct SparksScanProject {
    explicit SparksScanProject(const char* tag) noexcept {
        const int count = snprintf(root, sizeof(root), "rocks-sparks-scan-%s-%u", tag,
                                   static_cast<unsigned>(platform::CurrentProcessId()));
        rootBytes = count > 0 ? static_cast<usize>(count) : 0;
        made = rootBytes != 0 && rootBytes < sizeof(root) &&
               platform::MakeDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes);
    }

    ~SparksScanProject() noexcept {
        if (made) {
            CHECK(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, rootBytes));
        }
    }

    SparksScanProject(const SparksScanProject&) = delete;
    SparksScanProject& operator=(const SparksScanProject&) = delete;

    StringView Root() const noexcept {
        return StringView(root, rootBytes);
    }

    // root 아래 relative에 content 파일을 만들고(부모 폴더도 — 기본은 빈 파일) 수정 시각을 ticks로
    // 둔다.
    bool Write(const char* relative, int64 ticks,
               StringView content = StringView()) const noexcept {
        char path[512];
        const int count = snprintf(path, sizeof(path), "%s/%s", root, relative);
        if (count <= 0 || static_cast<usize>(count) >= sizeof(path)) {
            return false;
        }

        const usize bytes = static_cast<usize>(count);
        usize slash = bytes;
        while (slash > 0 && path[slash - 1] != '/') {
            --slash;
        }

        platform::FileSystem& files = platform::PhysicalFileSystem();
        if (!platform::MakeDirectoryTree(files, path, slash - 1)) {
            return false;
        }

        platform::File file;
        if (!file.Open(files, path, bytes, platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        if (!content.IsEmpty() && !file.WriteAll(content.Data(), content.ByteCount()).status) {
            (void)file.Close();
            return false;
        }

        if (!file.Close()) {
            return false;
        }

        return static_cast<bool>(files.SetModifiedTime(path, bytes, ticks));
    }

    char root[96] = {};
    usize rootBytes = 0;
    bool made = false;
};

} // namespace rocks::sparks_scan_test

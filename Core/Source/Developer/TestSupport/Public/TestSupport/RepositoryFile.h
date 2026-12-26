#pragma once

#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <Platform/Process.h>

// 저장소에 넣은 시험 고정 자료를 읽는 도구다. 시험 실행 파일은 저장소 안 out/에 있으므로, 실행 파일
// 위치에서 위로 올라가며 찾는다(작업 폴더와 무관하다).
namespace rocks::test {

inline constexpr usize RepositoryPathCapacity = 4096;

// relative(저장소 뿌리 기준, '/'로 시작)인 파일의 경로를 out에 쓴다. 없으면 거짓이다.
inline bool FindRepositoryFile(StringView relative, FixedStringBuilder& out) noexcept {
    char executable[RepositoryPathCapacity];
    usize length = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), length)) {
        return false;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    while (length != 0) {
        usize cut = length;
        while (cut != 0 && executable[cut - 1] != '/' && executable[cut - 1] != '\\') {
            --cut;
        }

        if (cut == 0) {
            return false;
        }

        length = cut - 1;
        out.Clear();
        if (!out.TryAppendFormat("{}{}", StringView(executable, length), relative)) {
            return false;
        }

        platform::FileInfo info;
        if (files.Stat(out.View().Data(), out.View().ByteCount(), info) &&
            info.type == platform::FileType::File) {
            return true;
        }
    }

    return false;
}

// relative 파일 전체를 file에 읽는다. 없거나 maxBytes보다 크거나 읽지 못하면 거짓이다.
//
// 사용 예:
//   Array<uint8> golden(allocator);
//   REQUIRE(test::LoadRepositoryFile(GoldenPath, MaxGoldenBytes, golden));
inline bool LoadRepositoryFile(StringView relative, uint64 maxBytes, Array<uint8>& file) noexcept {
    char pathText[RepositoryPathCapacity];
    FixedStringBuilder path{Span<char>(pathText)};
    bool existed = false;
    return FindRepositoryFile(relative, path) &&
           ReadWholeFile(platform::PhysicalFileSystem(), path.View(), maxBytes, file, existed) &&
           existed;
}

} // namespace rocks::test

#include <Core/CompanionProgram.h>

#include <Platform/File.h>
#include <Platform/Process.h>
#include <stdio.h>
#include <string.h>

namespace rocks {

namespace CompanionProgram_cpp {

constexpr usize PathBytes = 1024;
constexpr usize NameBytes = 128;
// 출력 폴더 이름 <도구>-<플랫폼>-<타깃>-<구성>의 '-' 수다.
constexpr uint32 OutputFolderDashes = 3;

bool IsSeparator(char character) noexcept {
    return character == '/' || character == '\\';
}

// text 안 end 앞에서 마지막 구분자 다음 자리다.
usize StartOfLeaf(StringView text, usize end) noexcept {
    while (end > 0 && !IsSeparator(text.Data()[end - 1])) {
        --end;
    }

    return end;
}

// directory(끝 구분자 포함) 안에 프로그램이 있으면 out에 두고 true다.
bool TryProgram(StringView directory, StringView name, char* out, usize capacity) noexcept {
    const char* const extensions[] = {".exe", ""};
    for (const char* const extension : extensions) {
        const int written =
            snprintf(out, capacity, "%.*s%.*s%s", static_cast<int>(directory.ByteCount()),
                     directory.Data(), static_cast<int>(name.ByteCount()), name.Data(), extension);
        if (written <= 0 || static_cast<usize>(written) >= capacity) {
            return false;
        }

        bool exists = false;
        if (platform::PhysicalFileSystem().FileExists(out, strlen(out), exists) && exists) {
            return true;
        }
    }

    return false;
}

// 형제 폴더 "<앞><target><뒤>"를 본다.
bool TrySibling(StringView before, const char* target, StringView after, StringView name, char* out,
                usize capacity) noexcept {
    char sibling[PathBytes] = {};
    const int written =
        snprintf(sibling, sizeof(sibling), "%.*s-%s%.*s", static_cast<int>(before.ByteCount()),
                 before.Data(), target, static_cast<int>(after.ByteCount()), after.Data());
    return written > 0 && static_cast<usize>(written) < sizeof(sibling) &&
           TryProgram(StringView(sibling, static_cast<usize>(written)), name, out, capacity);
}

// 파일을 마지막으로 쓴 시각이다. 읽지 못하면 0이다.
int64 ModifiedTicks(const char* path) noexcept {
    platform::FileInfo info;
    return platform::PhysicalFileSystem().Stat(path, strlen(path), info) ? info.modifiedTicks : 0;
}

StringView Slice(StringView text, usize begin, usize end) noexcept {
    return StringView(text.Data() + begin, end - begin);
}

} // namespace CompanionProgram_cpp

bool FindCompanionProgram(StringView name, char* out, usize capacity) noexcept {
    using namespace CompanionProgram_cpp;
    usize bytes = 0;
    char executable[PathBytes] = {};
    if (!platform::GetExecutablePath(executable, sizeof(executable), bytes)) {
        return false;
    }

    const StringView path(executable, bytes);
    return FindCompanionProgramFrom(name, Slice(path, 0, StartOfLeaf(path, bytes)), out, capacity);
}

bool FindCompanionProgramFrom(StringView name, StringView executableDirectory, char* out,
                              usize capacity) noexcept {
    using namespace CompanionProgram_cpp;
    const usize bytes = executableDirectory.ByteCount();
    if (out == nullptr || capacity == 0 || name.IsEmpty() || name.ByteCount() >= NameBytes ||
        bytes == 0 || bytes >= PathBytes || !IsSeparator(executableDirectory.Data()[bytes - 1])) {
        return false;
    }

    if (TryProgram(executableDirectory, name, out, capacity)) {
        return true;
    }

    // executableDirectory = "<out>/<폴더>/<bin>/"이다. <폴더>를 찾는다.
    const usize leafStart = StartOfLeaf(executableDirectory, bytes - 1);
    if (leafStart == 0) {
        return false;
    }

    char target[NameBytes] = {};
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char character = name.Data()[index];
        target[index] = character >= 'A' && character <= 'Z'
                            ? static_cast<char>(character - 'A' + 'a')
                            : character;
    }

    // <도구>-<플랫폼>-<타깃>-<구성>: 둘째 '-'와 마지막 '-' 사이가 타깃이다.
    const usize folderEnd = leafStart - 1;
    usize second = 0;
    usize last = 0;
    uint32 dashes = 0;
    for (usize index = StartOfLeaf(executableDirectory, folderEnd); index < folderEnd; ++index) {
        if (executableDirectory.Data()[index] == '-') {
            ++dashes;
            second = dashes == OutputFolderDashes - 1 ? index : second;
            last = index;
        }
    }

    char shared[PathBytes] = {};
    char own[PathBytes] = {};
    const bool hasShared =
        dashes >= OutputFolderDashes &&
        TrySibling(Slice(executableDirectory, 0, second), target,
                   Slice(executableDirectory, last, bytes), name, shared, sizeof(shared));
    const bool hasOwn =
        TrySibling(Slice(executableDirectory, 0, folderEnd), target,
                   Slice(executableDirectory, folderEnd, bytes), name, own, sizeof(own));
    if (!hasShared && !hasOwn) {
        return false;
    }

    // 출력 폴더를 직접 정한 빌드와 그러지 않은 빌드를 섞어 쓰면 한쪽에 옛 프로그램이 남는다.
    const bool isOwn = hasOwn && (!hasShared || ModifiedTicks(own) >= ModifiedTicks(shared));
    const char* const found = isOwn ? own : shared;
    const usize foundBytes = strlen(found);
    if (foundBytes >= capacity) {
        return false;
    }

    memcpy(out, found, foundBytes + 1);
    return true;
}

} // namespace rocks

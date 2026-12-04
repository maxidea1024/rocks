#include <ShaderCompiler/ShaderWorkerLocation.h>

#include <Base/InitializerList.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <stdio.h>
#include <string.h>

namespace rocks::shader {

namespace {

// 경로 버퍼 크기다(실행 파일 경로와 형제 출력 폴더 경로).
constexpr usize WorkerPathBytes = 1024;
// 선행 타깃 출력 폴더 이름의 타깃 부분이다(빌드 출력 이름 규칙 — 타깃 소문자).
constexpr char WorkerTargetName[] = "shadercompileworker";

bool IsSeparator(char c) noexcept {
    return c == '/' || c == '\\';
}

// directory(끝 구분자 포함) 안의 워커를 out에 둔다.
bool TryWorker(const char* directory, char* out, usize capacity) noexcept {
    for (const char* name : {"ShaderCompileWorker.exe", "ShaderCompileWorker"}) {
        const int written = snprintf(out, capacity, "%s%s", directory, name);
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

} // namespace

bool FindShaderCompileWorker(char* out, usize capacity) noexcept {
    if (out == nullptr || capacity == 0) {
        return false;
    }

    usize bytes = 0;
    char executable[WorkerPathBytes] = {};
    if (!platform::GetExecutablePath(executable, sizeof(executable), bytes)) {
        return false;
    }

    while (bytes > 0 && !IsSeparator(executable[bytes - 1])) {
        --bytes;
    }

    executable[bytes] = '\0';
    return FindShaderCompileWorkerFrom(executable, out, capacity);
}

bool FindShaderCompileWorkerFrom(const char* executableDirectory, char* out,
                                 usize capacity) noexcept {
    if (executableDirectory == nullptr || out == nullptr || capacity == 0) {
        return false;
    }

    const usize bytes = strlen(executableDirectory);
    if (bytes == 0 || bytes >= WorkerPathBytes || !IsSeparator(executableDirectory[bytes - 1])) {
        return false;
    }

    if (TryWorker(executableDirectory, out, capacity)) {
        return true;
    }

    // executableDirectory = "<out>/<폴더>/<bin>/"이다. <폴더>를 찾는다.
    const usize leafEnd = bytes - 1;
    usize leafStart = leafEnd;
    while (leafStart > 0 && !IsSeparator(executableDirectory[leafStart - 1])) {
        --leafStart;
    }

    if (leafStart == 0) {
        return false;
    }

    const usize folderEnd = leafStart - 1;
    usize folderStart = folderEnd;
    while (folderStart > 0 && !IsSeparator(executableDirectory[folderStart - 1])) {
        --folderStart;
    }

    // 기본 출력 <도구>-<플랫폼>-<타깃>-<구성>: 둘째 '-'와 마지막 '-' 사이가 타깃이다.
    usize second = 0;
    usize last = 0;
    uint32 dashes = 0;
    for (usize index = folderStart; index < folderEnd; ++index) {
        if (executableDirectory[index] == '-') {
            ++dashes;
            second = dashes == 2 ? index : second;
            last = index;
        }
    }

    char sibling[WorkerPathBytes] = {};
    if (dashes >= 3) {
        const int written = snprintf(
            sibling, sizeof(sibling), "%.*s-%s%.*s", static_cast<int>(second), executableDirectory,
            WorkerTargetName, static_cast<int>(bytes - last), executableDirectory + last);
        if (written > 0 && static_cast<usize>(written) < sizeof(sibling) &&
            TryWorker(sibling, out, capacity)) {
            return true;
        }
    }

    // 지정 출력 X(빌드 도구 SeparateTargetOutput — X-<타깃 소문자>): <out>/X/<bin>/이면
    // <out>/X-shadercompileworker/<bin>/이다.
    const int written =
        snprintf(sibling, sizeof(sibling), "%.*s-%s%s", static_cast<int>(folderEnd),
                 executableDirectory, WorkerTargetName, executableDirectory + folderEnd);
    return written > 0 && static_cast<usize>(written) < sizeof(sibling) &&
           TryWorker(sibling, out, capacity);
}

} // namespace rocks::shader

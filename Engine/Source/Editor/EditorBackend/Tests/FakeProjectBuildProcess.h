#pragma once

#include <cstring>

#include <EditorBackend/ProjectBuild/ProjectBuildProcess.h>
#include <Platform/File.h>
#include <TestSupport/Test.h>

// 프로젝트 도구 실행(다시 빌드·저장 compile) 시험이 같이 쓰는 가짜 빌드 프로세스다
// (Docs/Design/RocksStrata 30.4절 7 ST7d2, Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.97절).
namespace rocks::project_build_test {

inline constexpr usize MaxChunks = 32;
inline constexpr usize FakeArgumentCapacity = 32;
inline constexpr usize ArgumentTextBytes = 8192;
inline constexpr uint32 FakeNativeError = 5;
// 정상 취소로 끝난 러너의 종료 코드다(ROCKS-BUILD-CANCELLED — Rocks.Build.Cli).
inline constexpr uint32 StopExitCode = 130;

// 출력 조각을 차례로 돌려주는 가짜 빌드 프로세스다. 한 번 읽기는 조각 하나를 넘지 않는다.
class FakeBuildProcess final : public editor::ProjectBuildProcess {
public:
    platform::FileStatus Start(StringView tool,
                               Span<const StringView> arguments) noexcept override {
        if (resetOnStart) {
            ResetRun();
        }

        ++starts;
        toolBytes = 0;
        argumentCount = 0;
        usize used = 0;
        for (usize index = 0; index < tool.ByteCount() && index < sizeof(toolText); ++index) {
            toolText[toolBytes++] = tool.Data()[index];
        }

        for (const StringView argument : arguments) {
            if (argumentCount >= FakeArgumentCapacity ||
                used + argument.ByteCount() > ArgumentTextBytes) {
                CHECK(!"fake argument storage is full");
                break;
            }

            memcpy(argumentText + used, argument.Data(), argument.ByteCount());
            argumentViews[argumentCount++] = StringView(argumentText + used, argument.ByteCount());
            used += argument.ByteCount();
        }

        return startStatus;
    }

    platform::FileTransfer ReadOutput(Span<char> buffer) noexcept override {
        if (readFailure) {
            return {
                .status = {.code = platform::FileCode::SystemError, .nativeError = FakeNativeError},
                .bytes = 0};
        }

        if (cursor < chunkCount) {
            const StringView chunk = chunks[cursor];
            const usize remaining = chunk.ByteCount() - offset;
            const usize bytes = remaining < buffer.Size() ? remaining : buffer.Size();
            memcpy(buffer.Data(), chunk.Data() + offset, bytes);
            offset += bytes;
            if (offset == chunk.ByteCount()) {
                ++cursor;
                offset = 0;
            }

            return {.status = {}, .bytes = bytes};
        }

        return {.status = {.code = ended ? platform::FileCode::EndOfFile
                                         : platform::FileCode::NoProgress,
                           .nativeError = 0},
                .bytes = 0};
    }

    bool TryGetExit(editor::ProjectBuildExit& exit) noexcept override {
        if (!hasExit) {
            return false;
        }

        exit = exitValue;
        return true;
    }

    void RequestStop() noexcept override {
        ++stopRequests;
        if (exitOnStop) {
            Exit(StopExitCode);
        }
    }

    // 조각마다 waits를 센다. exitAfterWaits번째 기다림에서 끝난다(0이면 끝나지 않는다).
    bool WaitForExit(uint32 milliseconds) noexcept override {
        ++waits;
        waitedMilliseconds += milliseconds;
        if (exitAfterWaits != 0 && waits >= exitAfterWaits) {
            Exit(StopExitCode);
        }

        return hasExit;
    }

    void Terminate() noexcept override {
        ++terminates;
        hasExit = true;
        exitValue = {.exited = false, .code = 1};
    }

    void Push(StringView chunk) noexcept {
        REQUIRE(chunkCount < MaxChunks);
        chunks[chunkCount++] = chunk;
    }

    // 다음 Start를 위해 한 번 실행의 상태(출력 조각·끝)를 비운다(같은 객체로 여러 번 돌리는 시험 —
    // 저장 compile).
    void ResetRun() noexcept {
        readFailure = false;
        ended = false;
        hasExit = false;
        exitValue = {};
        waits = 0;
        exitAfterWaits = 0;
        chunkCount = 0;
        cursor = 0;
        offset = 0;
    }

    void Exit(uint32 code) noexcept {
        hasExit = true;
        exitValue = {.exited = true, .code = code};
    }

    StringView Tool() const noexcept {
        return StringView(toolText, toolBytes);
    }

    platform::FileStatus startStatus{};
    // 참이면 Start가 앞 실행의 상태를 비운다(ResetRun — 같은 객체로 여러 번 돌리는 저장 compile
    // 시험. 출력 조각은 Start 뒤에 넣는다).
    bool resetOnStart = false;
    bool readFailure = false;
    bool ended = false;
    bool hasExit = false;
    editor::ProjectBuildExit exitValue{};
    usize starts = 0;
    usize terminates = 0;
    usize stopRequests = 0;
    usize waits = 0;
    uint64 waitedMilliseconds = 0;
    usize exitAfterWaits = 0;
    // 참이면 RequestStop이 바로 끝낸다(러너가 곧바로 취소한 경우).
    bool exitOnStop = false;
    StringView chunks[MaxChunks];
    usize chunkCount = 0;
    usize cursor = 0;
    usize offset = 0;
    char toolText[512]{};
    usize toolBytes = 0;
    char argumentText[ArgumentTextBytes]{};
    StringView argumentViews[FakeArgumentCapacity];
    usize argumentCount = 0;
};

} // namespace rocks::project_build_test

#pragma once

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <Base/Types.h>
#include <Platform/Process.h>
#include <string.h>

// 에디터 원천 죽음 시험 지원이다: 같은 실행 파일을 자식 프로세스 probe로 돌려 Fatal로 끝나고
// stderr에 문구가 있는지 본다(probe 등록은 각 시험 파일이 RegisterProcessProbe로 한다).
namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
} // namespace rocks::test

namespace rocks::editor_source_test {

// 다른 스레드에서 원천을 쓴 Fatal 문구다(22.4절 5 AS5d2a·22.4.2 6).
constexpr const char* OtherThreadFatal = "EditorAssetSource used from another thread";

// probe mode의 scenario를 자식 프로세스로 돌린다. 정상 종료(0)가 아니고 stderr에 message가 있으면
// 참이다(실행 파일 경로·프로세스 시작 실패·시간 초과는 거짓). Fatal로 끝난 자식은 자기 시험 폴더를
// 지우지 못하므로 부모의 임시 폴더 안에서 돌리고 부모가 지운다.
inline bool ProbeFails(const char* mode, const char* scenario, const char* message) noexcept {
    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return false;
    }

    const asset_database_test::TempProject home("death-home");
    if (!home.made) {
        return false;
    }

    const platform::ProcessArgument arguments[] = {
        {"--process-probe", 15}, {mode, strlen(mode)}, {scenario, strlen(scenario)}};
    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = arguments;
    info.argumentCount = 3;
    info.workingDirectory = home.root;
    info.workingDirectoryBytes = home.rootBytes;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    // Fatal 앞 로그가 길어도 문구가 잘리지 않을 만큼이다.
    static char error[16384];
    platform::ProcessRunOptions options;
    options.error = error;
    options.errorCapacity = sizeof(error) - 1;
    const platform::ProcessRunResult run = platform::RunProcess(info, options);
    if (!run.status || run.timedOut) {
        return false;
    }

    error[run.errorBytes < sizeof(error) ? run.errorBytes : sizeof(error) - 1] = '\0';
    const bool abnormal = run.exit.kind != platform::ProcessExitKind::Exited || run.exit.code != 0;
    return abnormal && strstr(error, message) != nullptr;
}

} // namespace rocks::editor_source_test

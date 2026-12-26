#include <Core/Diagnostics/Log.h>
#include <Core/Diagnostics/LogSystem.h>

namespace rocks::test {

namespace {

constexpr LogCategory LogWriterReadyTests{"Tests.WriterReady"};

} // namespace

// 출력 스레드가 뜬 것을 기록 하나로 확인한다. 무할당 시험이 operator new 기준값을 재기 전에 부른다.
// Async의 Start는 스레드가 뜨기 전에 돌아오고, 정적으로 링크한 라이브러리의 thread_local 생성자
// (OIDN의 std::string)는 스레드가 뜰 때 할당한다. 그 할당은 로그의 것이 아니다.
//
// logs는 Start한 것이고, 다른 LogSystem이 설치되어 있지 않아야 한다. 기록 하나가 모든 sink에
// 남는다.
bool WaitForLogWriter(LogSystem& logs) noexcept {
    LogInstallScope installed(logs);
    Log::Error(LogWriterReadyTests, "the log writer is ready");
    return logs.Flush();
}

} // namespace rocks::test

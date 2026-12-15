#include "../Private/Shell/ShellTryoutPlayRequests.h"

#include <TestSupport/Test.h>

// 셸 Tryout의 Play 요청 상태 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.98절 c-D4·c-D5,
// 32.101절 S1·N5): 저장 compile 대기, Stop으로 기다림 끝내기, 재시작, 레벨 바뀜의 재시작 취소.
namespace shell_tryout_play_requests_tests_file {

using namespace rocks;
using namespace rocks::editor;

// 요청이 없으면 할 일이 없고, dirty가 아니면 바로 시작한다(요청은 한 번 쓰인다).
TEST(ShellTryoutPlayRequests_StartsWhenClean) {
    ShellTryoutPlayRequests requests;
    CHECK(requests.Next(false) == TryoutPlayStep::None);
    CHECK(requests.Next(true) == TryoutPlayStep::None);
    requests.RequestPlay();
    CHECK(requests.IsRequested());
    CHECK(requests.Next(false) == TryoutPlayStep::Start);
    CHECK(!requests.IsRequested());
    CHECK(!requests.IsWaiting());
    CHECK(requests.Next(false) == TryoutPlayStep::None);
}

// dirty면 기다리기 시작(한 번)·계속 기다림, compile이 끝나면 시작한다.
TEST(ShellTryoutPlayRequests_WaitsForCompile) {
    ShellTryoutPlayRequests requests;
    requests.RequestPlay();
    CHECK(requests.Next(true) == TryoutPlayStep::WaitBegan);
    CHECK(requests.IsWaiting());
    CHECK(requests.IsRequested());
    CHECK(requests.Next(true) == TryoutPlayStep::Waiting);
    CHECK(requests.Next(true) == TryoutPlayStep::Waiting);
    CHECK(requests.Next(false) == TryoutPlayStep::Start);
    CHECK(!requests.IsWaiting());
    CHECK(!requests.IsRequested());
}

// Stop은 기다림을 끝낸다(기다리던 중이었음을 알린다). 기다리지 않던 Cancel은 거짓이다.
TEST(ShellTryoutPlayRequests_StopEndsWait) {
    ShellTryoutPlayRequests requests;
    CHECK(!requests.Cancel());
    requests.RequestPlay();
    CHECK(requests.Next(true) == TryoutPlayStep::WaitBegan);
    CHECK(requests.Cancel());
    CHECK(!requests.IsWaiting());
    CHECK(!requests.IsRequested());
    CHECK(requests.Next(false) == TryoutPlayStep::None);

    // 다시 Play하면 대기를 처음부터 시작한다.
    requests.RequestPlay();
    CHECK(requests.Next(true) == TryoutPlayStep::WaitBegan);
}

// 재시작은 세션을 놓은 뒤 한 번이다. 그 사이 Stop·레벨 바뀜(Cancel)은 재시작을 지운다.
TEST(ShellTryoutPlayRequests_Restart) {
    ShellTryoutPlayRequests requests;
    CHECK(!requests.TakeRestart());
    CHECK(!requests.Cancel());
    requests.RequestRestartAfterStop();
    CHECK(requests.TakeRestart());
    CHECK(!requests.TakeRestart());

    requests.RequestRestartAfterStop();
    (void)requests.Cancel();
    CHECK(!requests.TakeRestart());
}

} // namespace shell_tryout_play_requests_tests_file

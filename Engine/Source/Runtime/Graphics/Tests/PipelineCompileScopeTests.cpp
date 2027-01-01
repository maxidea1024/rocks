#include <Graphics/PipelineCompileScope.h>
#include <TestSupport/Test.h>

// 드라이버 컴파일 동안만 장치 잠금을 놓는 범위의 시험이다(Docs/Design/PipelinePrewarm 5.1절).
using namespace rocks;

namespace pipeline_compile_scope_tests_file {

// 지금 아무도 잡지 않았는가다. 컴파일러의 잠금 분석은 범위 객체가 놓은 것을 모르므로 뺀다.
bool IsFree(platform::Mutex& gate) noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
    const bool taken = gate.TryLock();
    if (taken) {
        gate.Unlock();
    }

    return taken;
}

// 잠금이 놓인 동안 다른 호출이 들어와 함께 만들 때의 진행 수다.
uint32 RunningWithAnother(platform::Mutex& gate,
                          uint32& running) noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
    platform::LockGuard lock(gate);
    graphics::PipelineCompileScope compiling(gate, running);
    return running;
}

TEST(PipelineCompileScope_ReleasesTheGateWhileCompiling) {
    platform::Mutex gate;
    uint32 running = 0;
    {
        platform::LockGuard lock(gate);
        CHECK(!IsFree(gate));
        {
            graphics::PipelineCompileScope compiling(gate, running);
            CHECK(running == 1 && IsFree(gate));
            CHECK(RunningWithAnother(gate, running) == 2);
            CHECK(running == 1 && IsFree(gate));
        }

        CHECK(running == 0 && !IsFree(gate));
    }

    CHECK(IsFree(gate));
}

} // namespace pipeline_compile_scope_tests_file

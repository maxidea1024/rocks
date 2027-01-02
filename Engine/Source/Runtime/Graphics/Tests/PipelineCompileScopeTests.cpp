#include <Core/Memory/SystemAllocator.h>
#include <Graphics/PipelineCompileScope.h>
#include <TestSupport/Test.h>

// 드라이버 컴파일 동안만 장치 잠금을 놓는 범위와, 호출마다 따로 적는 실패 문구의
// 시험이다(Docs/Design/PipelinePrewarm 5.1·5.3절).
using namespace rocks;

namespace pipeline_compile_scope_tests_file {

using graphics::PipelineCompileCall;
using graphics::PipelineCompileContext;
using graphics::PipelineCompileScope;
using graphics::PipelineCompileState;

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
                          PipelineCompileState& state) noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
    platform::LockGuard lock(gate);
    PipelineCompileScope compiling(gate, state);
    return state.running;
}

// backend의 실패 함수가 하듯 문구를 적는다.
void Write(PipelineCompileState& state, String& lastError, StringView text) noexcept {
    CHECK(state.ErrorText(lastError).TryAssign(text));
}

// begin과 end가 불린 차례와 그때 잠금이 놓여 있었는지를 적는다.
struct CallLog {
    platform::Mutex* gate = nullptr;
    char order[16] = {};
    uint32 count = 0;
    bool unlocked = true;

    void Add(char step) noexcept {
        unlocked = unlocked && IsFree(*gate);
        if (count + 1 < sizeof(order)) {
            order[count++] = step;
        }
    }

    static void Begin(void* user) noexcept {
        static_cast<CallLog*>(user)->Add('b');
    }

    static void End(void* user) noexcept {
        static_cast<CallLog*>(user)->Add('e');
    }
};

TEST(PipelineCompileScope_ReleasesTheGateWhileCompiling) {
    platform::Mutex gate;
    PipelineCompileState state;
    {
        platform::LockGuard lock(gate);
        CHECK(!IsFree(gate));
        {
            PipelineCompileScope compiling(gate, state);
            CHECK(state.running == 1 && IsFree(gate));
            CHECK(RunningWithAnother(gate, state) == 2);
            CHECK(state.running == 1 && IsFree(gate));
        }

        CHECK(state.running == 0 && !IsFree(gate));
    }

    CHECK(IsFree(gate));
}

// 문맥의 함수는 드라이버를 부르는 동안만 감싸고, 그때 잠금은 놓여 있다.
TEST(PipelineCompileScope_CallsTheContextOutsideTheGate) {
    platform::Mutex gate;
    PipelineCompileState state;
    SystemAllocator heap;
    CallLog log;
    log.gate = &gate;
    PipelineCompileContext context;
    context.begin = &CallLog::Begin;
    context.end = &CallLog::End;
    context.user = &log;
    {
        platform::LockGuard lock(gate);
        PipelineCompileCall call(state, &context, heap);
        CHECK(log.count == 0);
        for (uint32 step = 0; step < 2; ++step) {
            PipelineCompileScope compiling(gate, state);
            CHECK(log.count == step * 2 + 1);
        }

        CHECK(log.count == 4);
    }

    CHECK(StringView(log.order) == "bebe" && log.unlocked);
}

// 문맥이 걸린 호출의 문구는 문맥에만 남고, 잠금을 놓은 동안 다른 호출이 적는 것과 섞이지 않는다.
TEST(PipelineCompileCall_KeepsItsOwnFailureText) {
    platform::Mutex gate;
    PipelineCompileState state;
    SystemAllocator heap;
    String lastError(heap);
    PipelineCompileContext first;
    PipelineCompileContext second;
    {
        platform::LockGuard lock(gate);
        PipelineCompileCall call(state, &first, heap);
        {
            PipelineCompileScope compiling(gate, state);
            // 잠금을 얻은 다른 스레드가 하는 일이다: 문맥 없는 실패 하나와 문맥이 걸린 실패 하나.
            Write(state, lastError, "the buffer failed");
            {
                PipelineCompileCall other(state, &second, heap);
                Write(state, lastError, "the second failed");
            }

            CHECK(StringView(second.error) == "the second failed");
            CHECK(state.call == nullptr);
        }

        Write(state, lastError, "the first failed");
        CHECK(StringView(first.error).ByteCount() == 0);
    }

    CHECK(StringView(first.error) == "the first failed");
    CHECK(StringView(second.error) == "the second failed");
    CHECK(lastError.View() == "the buffer failed");
    CHECK(state.call == nullptr);

    // 문맥이 없으면 전처럼 장치의 문구다.
    PipelineCompileCall plain(state, nullptr, heap);
    Write(state, lastError, "the plain call failed");
    CHECK(lastError.View() == "the plain call failed");
}

// 성공한 호출은 앞서 쓴 문맥의 문구를 지운다.
TEST(PipelineCompileCall_ClearsTheTextOfAnEarlierFailure) {
    PipelineCompileState state;
    SystemAllocator heap;
    String lastError(heap);
    PipelineCompileContext context;
    {
        PipelineCompileCall call(state, &context, heap);
        Write(state, lastError, "failed");
    }

    CHECK(StringView(context.error) == "failed");
    {
        PipelineCompileCall call(state, &context, heap);
    }

    CHECK(StringView(context.error).ByteCount() == 0);
}

// 긴 문구는 글자 중간에서 끊지 않는다.
TEST(PipelineCompileCall_CutsLongTextAtACharacter) {
    PipelineCompileState state;
    SystemAllocator heap;
    String lastError(heap);
    PipelineCompileContext context;
    constexpr usize Room = PipelineCompileContext::ErrorBytes - 1;
    {
        PipelineCompileCall call(state, &context, heap);
        String& text = state.ErrorText(lastError);
        for (usize index = 0; index < Room; ++index) {
            CHECK(text.TryAppend("x"));
        }
    }

    // 꼭 맞으면 그대로다.
    CHECK(StringView(context.error).ByteCount() == Room);
    {
        PipelineCompileCall call(state, &context, heap);
        String& text = state.ErrorText(lastError);
        for (usize index = 0; index < Room - 1; ++index) {
            CHECK(text.TryAppend("x"));
        }

        // 3 byte 글자의 첫 byte만 들어갈 자리가 남았다.
        CHECK(text.TryAppend("\xEA\xB0\x80"));
    }

    CHECK(StringView(context.error).ByteCount() == Room - 1);
}

} // namespace pipeline_compile_scope_tests_file

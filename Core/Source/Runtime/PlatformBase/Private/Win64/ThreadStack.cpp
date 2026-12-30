#include <Platform/ThreadStack.h>

#include <Platform/Clock.h>
#include <Platform/Sync.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 되짚는 문맥과 모은 주소다.
struct ThreadStackWalk {
    CONTEXT context{};
    uint64 addresses[MaxThreadStackFrames] = {};
    usize count = 0;
};

// 두 스레드가 서로를 세우면 둘 다 깨어나지 못하므로 한 번에 하나만 읽는다.
Mutex threadStackGate;

// 문맥이 가리키는 함수에서 부른 함수로 옮긴다. 더 되짚을 수 없으면 false다.
ROCKS_NOINLINE bool StepToCaller(CONTEXT& context, bool innermost) noexcept {
    const DWORD64 stack = context.Rsp;
    DWORD64 image = 0;
    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
    if (function == nullptr) {
        // 다른 함수를 부르지 않고 스택도 쓰지 않는 함수다. 돌아갈 주소가 스택 맨 위에 있다. 가장
        // 안쪽이 아니면 알 수 없는 코드다.
        if (!innermost) {
            return false;
        }

        context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
        context.Rsp += sizeof(DWORD64);
        return context.Rip != 0;
    }

    void* handler = nullptr;
    DWORD64 frame = 0;
    (void)RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &handler,
                           &frame, nullptr);
    // 스택은 부른 쪽으로 갈수록 커진다. 아니면 되짚은 값이 깨졌다.
    return context.Rip != 0 && context.Rsp > stack;
}

ROCKS_NOINLINE void WalkFrames(ThreadStackWalk& walk, usize capacity) noexcept {
    while (walk.count < capacity) {
        walk.addresses[walk.count++] = walk.context.Rip;
        if (!StepToCaller(walk.context, walk.count == 1)) {
            return;
        }
    }
}

// 스레드를 세워 둔 동안 부르므로 할당하지 않는다. 되짚기 정보가 없는 코드(드라이버가 끼워 넣은
// 코드)에서 틀린 주소를 읽어도 거기까지 모은 것을 쓴다(UE CaptureStackTraceInternal). 보호 블록에는
// 인라인되지 않는 호출 하나만 둔다.
ROCKS_NOINLINE void WalkThreadStack(ThreadStackWalk& walk, usize capacity) noexcept {
    __try {
        WalkFrames(walk, capacity);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// 주소를 모듈 파일 이름과 오프셋으로 바꾼다.
void DescribeAddress(uint64 address, ThreadStackFrame& frame) noexcept {
    frame = {};
    frame.offset = address;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(address), &module)) {
        return;
    }

    frame.offset = address - reinterpret_cast<uint64>(module);
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(module, path, MAX_PATH);
    DWORD name = 0;
    for (DWORD index = 0; index < length; ++index) {
        if (path[index] == L'\\') {
            name = index + 1;
        }
    }

    // 이름이 길면 들어갈 때까지 뒤를 줄인다.
    for (DWORD end = length; end > name; --end) {
        const int bytes = WideCharToMultiByte(
            CP_UTF8, WC_ERR_INVALID_CHARS, path + name, static_cast<int>(end - name), frame.module,
            static_cast<int>(ThreadStackFrame::MaxModuleBytes), nullptr, nullptr);
        if (bytes > 0) {
            frame.module[bytes] = '\0';
            return;
        }
    }

    frame.module[0] = '\0';
}

} // namespace

usize CaptureThreadStack(uint64 threadId, ThreadStackFrame* frames, usize capacity) noexcept {
    if (frames == nullptr || capacity == 0 || threadId == 0 || threadId > MAXDWORD) {
        return 0;
    }

    capacity = capacity < MaxThreadStackFrames ? capacity : MaxThreadStackFrames;
    LockGuard lock(threadStackGate);
    ThreadStackWalk walk;
    if (threadId == CurrentThreadId()) {
        RtlCaptureContext(&walk.context);
        WalkThreadStack(walk, capacity);
    } else {
        const HANDLE thread = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME |
                                             THREAD_QUERY_LIMITED_INFORMATION,
                                         FALSE, static_cast<DWORD>(threadId));
        if (thread == nullptr) {
            return 0;
        }

        // 번호는 프로세스 사이에서 겹치지 않으므로 남의 스레드를 세우지 않게 확인한다.
        if (GetProcessIdOfThread(thread) == GetCurrentProcessId() &&
            SuspendThread(thread) != static_cast<DWORD>(-1)) {
            // 세우는 요청은 바로 돌아온다. 문맥을 읽으면 실제로 멈출 때까지 기다린다.
            walk.context.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(thread, &walk.context)) {
                WalkThreadStack(walk, capacity);
            }

            (void)ResumeThread(thread);
        }

        CloseHandle(thread);
    }

    for (usize index = 0; index < walk.count; ++index) {
        DescribeAddress(walk.addresses[index], frames[index]);
    }

    return walk.count;
}

} // namespace rocks::platform

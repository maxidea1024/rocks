#include <Platform/ThreadStack.h>

#include <Platform/Clock.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::platform {

namespace {

// 문맥이 가리키는 곳부터 부른 쪽으로 되짚어 주소를 모은다. 스레드를 세워 둔 동안 부르므로 할당하지
// 않는다.
usize WalkThreadStack(CONTEXT& context, uint64* addresses, usize capacity) noexcept {
    usize count = 0;
    while (count < capacity && context.Rip != 0) {
        addresses[count++] = context.Rip;
        const DWORD64 stack = context.Rsp;
        DWORD64 image = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
        if (function == nullptr) {
            // 다른 함수를 부르지 않고 스택도 쓰지 않는 함수다. 돌아갈 주소가 스택 맨 위에 있다.
            // 첫 호출이 아니면 알 수 없는 코드이므로 멈춘다.
            if (count != 1) {
                break;
            }

            context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
            context.Rsp += sizeof(DWORD64);
            continue;
        }

        void* handler = nullptr;
        DWORD64 frame = 0;
        (void)RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context, &handler,
                               &frame, nullptr);
        // 스택은 부른 쪽으로 갈수록 커진다. 아니면 되짚은 값이 깨졌다.
        if (context.Rsp <= stack) {
            break;
        }
    }

    return count;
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
    uint64 addresses[MaxThreadStackFrames] = {};
    usize count = 0;
    CONTEXT context{};
    if (threadId == CurrentThreadId()) {
        RtlCaptureContext(&context);
        count = WalkThreadStack(context, addresses, capacity);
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
            context.ContextFlags = CONTEXT_FULL;
            if (GetThreadContext(thread, &context)) {
                count = WalkThreadStack(context, addresses, capacity);
            }

            (void)ResumeThread(thread);
        }

        CloseHandle(thread);
    }

    for (usize index = 0; index < count; ++index) {
        DescribeAddress(addresses[index], frames[index]);
    }

    return count;
}

} // namespace rocks::platform

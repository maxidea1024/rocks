#include "AgentChatProcess.h"

#include <Core/FileError.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr usize ChatReadBytes = 16 * 1024;
// 출력을 기다리는 시간이다. 보낼 줄과 멈춤은 늦어도 이만큼 뒤에 본다.
constexpr uint32 ChatReadMilliseconds = 50;
constexpr uint32 ChatWriteMilliseconds = 50;
// 출력을 닫은 프로그램이 끝나기를 기다리는 시간이다.
constexpr uint32 ChatExitMilliseconds = 1000;
// 까닭으로 보일 오류 출력의 상한이다. 뒤쪽을 남긴다.
constexpr usize KeptErrorBytes = 2048;

// 오류 출력을 읽어 뒤쪽만 남긴다. 기다리지 않는다.
void ReadErrors(platform::Process& process, String& errors) noexcept {
    char buffer[1024];
    for (;;) {
        const platform::FileTransfer read =
            process.Read(platform::ProcessStream::Error, buffer, sizeof(buffer), 0);
        if (!read.status || read.bytes == 0) {
            return;
        }

        if (errors.ByteCount() + read.bytes > KeptErrorBytes) {
            errors.Clear();
        }

        // 까닭을 보이지 못할 뿐이다.
        static_cast<void>(errors.TryAppend(StringView(buffer, read.bytes)));
    }
}

} // namespace

AgentChatProcess::AgentChatProcess(Allocator& allocator, void (*queued)() noexcept) noexcept
    : allocator_(allocator), queued_(queued), command_(allocator), outgoing_(allocator),
      incoming_(allocator) {
}

AgentChatProcess::~AgentChatProcess() noexcept {
    Stop();
    if (thread_.IsJoinable()) {
        static_cast<void>(thread_.Join());
    }
}

Result<void> AgentChatProcess::Start(const AgentChatCommand& command) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 앞 프로그램의 스레드는 멈추라는 말을 들었거나 끝나는 중이다.
    if (thread_.IsJoinable()) {
        static_cast<void>(thread_.Join());
    }

    command_.arguments.Clear();
    Result<void> copied = command_.program.TryAssign(command.program.View());
    if (copied) {
        copied = command_.directory.TryAssign(command.directory.View());
    }

    for (const String& argument : command.arguments) {
        if (copied) {
            auto clone = argument.TryClone(allocator_);
            copied = clone ? command_.arguments.TryPushBack(Move(clone.Value()))
                           : Result<void>::Failure(clone.Error());
        }
    }

    if (!copied) {
        return copied;
    }

    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        running_ = true;
        stopping_ = false;
        outgoing_.Clear();
        incoming_.Clear();
    }

    platform::ThreadOptions options;
    options.name = "EditorAgentChat";
    if (thread_.Start(&WorkThread, this, options) != platform::ThreadStatus::Success) {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        running_ = false;
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

Result<void> AgentChatProcess::Send(StringView lines) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return running_ ? outgoing_.TryAppend(lines) : Result<void>::Failure(ErrorCode::NotReady);
}

void AgentChatProcess::Stop() noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    running_ = false;
    stopping_ = true;
    outgoing_.Clear();
    incoming_.Clear();
}

bool AgentChatProcess::IsRunning() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return running_;
}

bool AgentChatProcess::HasEvents() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return !incoming_.IsEmpty();
}

void AgentChatProcess::Take(Array<AgentChatLinkEvent>& events) noexcept {
    events.Clear();
    platform::LockGuard<platform::Mutex> lock(mutex_);
    Array<AgentChatLinkEvent> taken = Move(incoming_);
    incoming_ = Move(events);
    events = Move(taken);
}

void AgentChatProcess::WorkThread(void* process) noexcept {
    static_cast<AgentChatProcess*>(process)->Work();
}

bool AgentChatProcess::IsStopping() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return stopping_;
}

bool AgentChatProcess::Queue(AgentChatLinkEventKind kind, StringView text) noexcept {
    AgentChatLinkEvent event(allocator_);
    event.kind = kind;
    const bool copied = static_cast<bool>(event.text.TryAssign(text));
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        if (stopping_) {
            return false;
        }

        if (kind == AgentChatLinkEventKind::Ended) {
            running_ = false;
        } else if (!copied) {
            return false;
        }

        if (!incoming_.TryPushBack(Move(event))) {
            return false;
        }
    }

    if (queued_ != nullptr) {
        queued_();
    }

    return true;
}

bool AgentChatProcess::QueueLines(StringView bytes, String& pending) noexcept {
    usize begin = 0;
    for (usize index = 0; index < bytes.ByteCount(); ++index) {
        if (bytes.Data()[index] != '\n') {
            continue;
        }

        if (!pending.TryAppend(StringView(bytes.Data() + begin, index - begin))) {
            return false;
        }

        begin = index + 1;
        const StringView line = pending.View().TrimAscii();
        if (!line.IsEmpty() && !Queue(AgentChatLinkEventKind::Line, line)) {
            return false;
        }

        pending.Clear();
    }

    return pending.TryAppend(StringView(bytes.Data() + begin, bytes.ByteCount() - begin)) &&
           pending.ByteCount() <= MaxLineBytes;
}

bool AgentChatProcess::WriteSome(platform::Process& process, String& sending,
                                 usize& sent) noexcept {
    if (sent == sending.ByteCount()) {
        sending.Clear();
        sent = 0;
        platform::LockGuard<platform::Mutex> lock(mutex_);
        sending.Swap(outgoing_);
    }

    if (sending.IsEmpty()) {
        return true;
    }

    const platform::FileTransfer written = process.WriteInput(
        sending.Data() + sent, sending.ByteCount() - sent, ChatWriteMilliseconds);
    sent += written.bytes;
    return written.status || written.status.code == platform::FileCode::NoProgress;
}

bool AgentChatProcess::Carry(platform::Process& process, String& errors) noexcept {
    String sending(allocator_);
    String pending(allocator_);
    usize sent = 0;
    bool writable = true;
    char buffer[ChatReadBytes];
    while (!IsStopping()) {
        // 입력을 닫은 프로그램도 까닭은 출력에 남기므로 읽기는 이어 간다.
        writable = writable && WriteSome(process, sending, sent);
        const platform::FileTransfer read = process.Read(platform::ProcessStream::Output, buffer,
                                                         sizeof(buffer), ChatReadMilliseconds);
        ReadErrors(process, errors);
        if (read.status) {
            if (!QueueLines(StringView(buffer, read.bytes), pending)) {
                return false;
            }
        } else if (read.status.code != platform::FileCode::NoProgress) {
            return true;
        }
    }

    return false;
}

void AgentChatProcess::Work() noexcept {
    Array<platform::ProcessArgument> arguments(allocator_);
    for (const String& argument : command_.arguments) {
        if (!arguments.TryPushBack({argument.Data(), argument.ByteCount()})) {
            static_cast<void>(Queue(AgentChatLinkEventKind::Ended, "out of memory"));
            return;
        }
    }

    platform::ProcessStartInfo info;
    info.executable = command_.program.Data();
    info.executableBytes = command_.program.ByteCount();
    info.arguments = arguments.Data();
    info.argumentCount = arguments.Size();
    info.workingDirectory = command_.directory.Data();
    info.workingDirectoryBytes = command_.directory.ByteCount();
    info.input = platform::ProcessStreamMode::Pipe;
    info.output = platform::ProcessStreamMode::Pipe;
    info.error = platform::ProcessStreamMode::Pipe;
    platform::Process process;
    if (const platform::FileStatus started = process.Start(info); !started) {
        static_cast<void>(
            Queue(AgentChatLinkEventKind::Ended, ErrorCodeName(FileErrorCode(started))));
        return;
    }

    String errors(allocator_);
    if (Carry(process, errors)) {
        static_cast<void>(process.Wait(ChatExitMilliseconds));
        ReadErrors(process, errors);
    }

    process.Close();
    // Windows의 셸은 오류를 시스템 코드 페이지로 쓴다. 읽을 수 없는 글은 보이지 않는다.
    const StringView reason = errors.View().TrimAscii();
    static_cast<void>(
        Queue(AgentChatLinkEventKind::Ended, reason.IsValidUtf8() ? reason : StringView()));
}

} // namespace rocks::editor

#include <SparksDebugLink/DebugLinkConnection.h>

#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Process.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include "DebugLinkGreeting.h"

namespace rocks::sparks {

namespace {

// 붙는 쪽의 첫 버퍼다. 긴 메시지는 온 만큼 늘린다(잘못된 길이 하나로 상한만큼 할당하지 않는다).
constexpr usize ReadStepBytes = usize(64) << 10;

ErrorCode LinkError(platform::FileStatus status) noexcept {
    return status.code == platform::FileCode::AccessDenied ? ErrorCode::PermissionDenied
           : status.code == platform::FileCode::NoProgress ? ErrorCode::Busy
                                                           : FileErrorCode(status);
}

// 시간이 지나면 연결을 끊는다. 답하지 않는 상대의 Read를 끝내는 데 쓴다. link보다 먼저 사라져야
// 한다.
class LinkDeadline final {
public:
    LinkDeadline(DebugLinkConnection& link, uint32 milliseconds) noexcept
        : link_(link), milliseconds_(milliseconds) {
    }

    ~LinkDeadline() noexcept {
        static_cast<void>(Finish());
    }

    LinkDeadline(const LinkDeadline&) = delete;
    LinkDeadline& operator=(const LinkDeadline&) = delete;

    bool Start() noexcept {
        platform::ThreadOptions options;
        options.name = "SparksDebugAsk";
        return thread_.Start(
                   [](void* context) noexcept {
                       LinkDeadline& self = *static_cast<LinkDeadline*>(context);
                       if (self.finished_.Wait(self.milliseconds_) ==
                           platform::WaitResult::TimedOut) {
                           self.expired_ = true;
                           self.link_.Shutdown();
                       }
                   },
                   this, options) == platform::ThreadStatus::Success;
    }

    // 재는 것을 끝낸다. 시간이 지나 끊었으면 true다.
    bool Finish() noexcept {
        finished_.Signal();
        if (thread_.IsJoinable()) {
            static_cast<void>(thread_.Join());
        }

        return expired_;
    }

private:
    DebugLinkConnection& link_;
    uint32 milliseconds_;
    platform::ManualResetEvent finished_;
    bool expired_ = false; // 스레드가 끝난 뒤에 읽는다
    platform::Thread thread_;
};

} // namespace

Result<bool> DebugLinkConnection::ReadAll(void* data, usize bytes) noexcept {
    usize done = 0;
    while (done < bytes) {
        const platform::FileTransfer read =
            channel_.Read(static_cast<char*>(data) + done, bytes - done);
        if (read.status.code != platform::FileCode::Success) {
            const bool ended = read.status.code == platform::FileCode::EndOfFile ||
                               read.status.code == platform::FileCode::NotOpen;
            if (!ended) {
                return Result<bool>::Failure(LinkError(read.status));
            }

            // 메시지 가운데서 끊겼다. 이쪽에서 Shutdown했으면 끝난 것이다.
            return done == 0 || read.status.code == platform::FileCode::NotOpen
                       ? Result<bool>::Success(false)
                       : Result<bool>::Failure(ErrorCode::CorruptData);
        }

        done += read.bytes;
    }

    return Result<bool>::Success(true);
}

Result<bool> DebugLinkConnection::Read(String& message) noexcept {
    uint8 header[4] = {};
    auto more = ReadAll(header, sizeof(header));
    if (!more || !more.Value()) {
        return more;
    }

    const usize bytes =
        usize(header[0]) | usize(header[1]) << 8 | usize(header[2]) << 16 | usize(header[3]) << 24;
    if (bytes > MaxDebugMessageBytes) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    Array<char> text(message.GetAllocator());
    while (text.Size() < bytes) {
        const usize start = text.Size();
        const usize step = bytes - start < ReadStepBytes ? bytes - start : ReadStepBytes;
        if (auto resized = text.TryResize(start + step); !resized) {
            return Result<bool>::Failure(resized.Error());
        }

        more = ReadAll(text.Data() + start, step);
        if (!more) {
            return more;
        }

        if (!more.Value()) {
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }
    }

    const StringView view(text.Data(), text.Size());
    if (!view.IsValidUtf8()) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    if (auto assigned = message.TryAssign(view); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> DebugLinkConnection::Write(StringView message) noexcept {
    const usize bytes = message.ByteCount();
    if (bytes > MaxDebugMessageBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint8 header[4] = {static_cast<uint8>(bytes), static_cast<uint8>(bytes >> 8),
                             static_cast<uint8>(bytes >> 16), static_cast<uint8>(bytes >> 24)};
    platform::FileTransfer written = channel_.Write(header, sizeof(header));
    if (written.status.code == platform::FileCode::Success) {
        written = channel_.Write(message.Data(), bytes);
    }

    if (written.status.code == platform::FileCode::Success) {
        return Result<void>::Success();
    }

    const bool ended = written.status.code == platform::FileCode::EndOfFile ||
                       written.status.code == platform::FileCode::NotOpen;
    return Result<void>::Failure(ended ? ErrorCode::Cancelled : LinkError(written.status));
}

Result<void> DebugLinkConnection::Open(uint32 process, uint32 timeoutMilliseconds) noexcept {
    const platform::FileStatus status = channel_.Connect(
        DebugLinkPrefix.Data(), DebugLinkPrefix.ByteCount(), process, timeoutMilliseconds);
    return status.code == platform::FileCode::Success ? Result<void>::Success()
                                                      : Result<void>::Failure(LinkError(status));
}

Result<void> DebugLinkConnection::Greet(bool query, DebugLinkPeer& game) noexcept {
    StringBuilder<256> hello(game.project.GetAllocator());
    DebugLinkGreeting greeting;
    greeting.query = query;
    if (auto made = WriteGreeting(hello, greeting); !made) {
        return made;
    }

    // 거절한 게임은 인사를 읽지 않고 닫을 수 있다. 쓰지 못했어도 까닭은 읽는다.
    if (auto written = Write(hello.View()); !written && written.Error() != ErrorCode::Cancelled) {
        return written;
    }

    String answer(game.project.GetAllocator());
    auto read = Read(answer);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    bool asked = false;
    return read.Value() ? ReadGreeting(answer.View(), game, asked)
                        : Result<void>::Failure(ErrorCode::Cancelled);
}

Result<void> DebugLinkConnection::Describe(uint32 process, uint32 timeoutMilliseconds,
                                           DebugLinkPeer& game) noexcept {
    DebugLinkConnection link;
    if (auto opened = link.Open(process, timeoutMilliseconds); !opened) {
        return opened;
    }

    LinkDeadline deadline(link, timeoutMilliseconds);
    if (!deadline.Start()) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    auto greeted = link.Greet(true, game);
    if (deadline.Finish() && !greeted) {
        // 답이 시간 끝에 맞춰 왔으면 답이 이긴다.
        greeted = Result<void>::Failure(ErrorCode::Busy);
    }

    return greeted;
}

Result<void> DebugLinkConnection::Connect(uint32 process, uint32 timeoutMilliseconds,
                                          DebugLinkPeer& game) noexcept {
    if (channel_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto opened = Open(process, timeoutMilliseconds); !opened) {
        return opened;
    }

    Result<void> result = Result<void>::Failure(ErrorCode::DependencyFailed);
    {
        LinkDeadline deadline(*this, timeoutMilliseconds);
        if (deadline.Start()) {
            result = Greet(false, game);
            if (deadline.Finish()) {
                // 이미 끊은 연결이다. 답이 시간 끝에 맞춰 왔어도 쓸 수 없다.
                result = Result<void>::Failure(ErrorCode::Busy);
            }
        }
    }

    if (result && (game.version != DebugLinkVersion || !game.error.IsEmpty())) {
        result = Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!result) {
        channel_.Close();
    }

    return result;
}

Result<void> EnumerateDebugProcesses(Array<uint32>& out) noexcept {
    out.Clear();
    usize capacity = 16;
    for (;;) {
        if (auto resized = out.TryResize(capacity); !resized) {
            return resized;
        }

        usize count = 0;
        const platform::FileStatus status = platform::EnumerateLocalChannels(
            DebugLinkPrefix.Data(), DebugLinkPrefix.ByteCount(), out.Data(), out.Size(), count);
        if (status.code == platform::FileCode::Overflow) {
            // 세는 사이에 더 열릴 수 있다.
            capacity = count + 16;
            continue;
        }

        if (status.code != platform::FileCode::Success) {
            out.Clear();
            return Result<void>::Failure(LinkError(status));
        }

        return out.TryResize(count);
    }
}

} // namespace rocks::sparks

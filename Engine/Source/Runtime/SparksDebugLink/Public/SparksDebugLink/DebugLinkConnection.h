#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/LocalChannel.h>

// 디버그 adapter와 게임이 주고받는 메시지 통로다(Docs/Design/SparksDebugger.ko.md 5.2절). 메시지는
// 길이(u32, little endian) 뒤 UTF-8 JSON 하나다. 이 파일은 JSON의 뜻을 모른다.
//
// 사용 예(adapter 쪽):
//   Array<uint32> processes(allocator);
//   (void)EnumerateDebugProcesses(processes);
//   DebugLinkConnection link;
//   DebugLinkPeer game(allocator);
//   if (link.Connect(processes[0], 5'000, game)) {      // 버전 인사까지 끝낸다
//       (void)link.Write(R"({"id":1,"command":"threads"})");
//       String message(allocator);
//       while (link.Read(message).ValueOr(false)) { ... }
//   }

namespace rocks::sparks {

// 인사에 싣는 프로토콜 버전이다. 메시지의 뜻이 바뀌면 올린다.
inline constexpr uint32 DebugLinkVersion = 1;
// 메시지 하나의 최대 byte 수다.
inline constexpr usize MaxDebugMessageBytes = usize(16) << 20;

// 인사에서 상대가 밝힌 것이다.
struct DebugLinkPeer {
    explicit DebugLinkPeer(Allocator& allocator) noexcept
        : project(allocator), kind(allocator), error(allocator) {
    }

    uint32 process = 0;
    uint32 version = 0;
    String project; // 프로젝트 이름(모르면 빈 글자)
    String kind;    // "Strata", "Game"
    String error;   // 거절한 까닭(거절하지 않았으면 빈 글자)
};

// 스레드: Read 하나와 Write 하나는 서로 다른 스레드에서 동시에 불러도 된다. Shutdown은 그 도중에
// 불러도 된다. 나머지는 다른 호출과 겹치면 안 된다(platform::LocalConnection과 같다).
class ROCKS_SPARKSDEBUGLINK_API DebugLinkConnection final {
public:
    DebugLinkConnection() noexcept = default;

    // process 게임에 붙고 인사한다. 실패: 게임이 없으면 NotFound, 시간 안에 받지
    // 않거나 받고도 그 시간 안에 답하지 않으면 Busy, 다른 사용자의 게임이면 PermissionDenied,
    // 게임이 거절하거나 버전이 다르면 Unsupported(game.error가 까닭), 이미 열려 있으면
    // WrongContext.
    Result<void> Connect(uint32 process, uint32 timeoutMilliseconds, DebugLinkPeer& game) noexcept;

    // process 게임이 무엇인지만 묻는다. 붙지 않으므로 게임 스레드는 모르고, 다른 디버거가 붙어
    // 있어도 답을 받는다(그때는 game.error가 있다). 버전이 다른 게임도 성공이다(game.version).
    // 실패: 게임이 없으면 NotFound, 시간 안에 답하지 않으면 Busy, 다른 사용자의 게임이면
    // PermissionDenied, 답이 인사가 아니면 CorruptData, 답하지 않고 끊으면 Cancelled.
    //
    // 사용 예:
    //   DebugLinkPeer game(allocator);
    //   if (DebugLinkConnection::Describe(process, 2'000, game)) {
    //       Show(process, game.project.View(), game.kind.View());
    //   }
    static Result<void> Describe(uint32 process, uint32 timeoutMilliseconds,
                                 DebugLinkPeer& game) noexcept;

    bool IsOpen() const noexcept {
        return channel_.IsOpen();
    }

    // 다음 메시지를 기다려 message에 둔다. 상대가 닫았거나 Shutdown했으면 false다. 실패: 상한을
    // 넘는 길이·중간에 끊긴 메시지·UTF-8이 아닌 내용은 CorruptData, 할당 실패는 OutOfMemory.
    // 실패한 뒤에는 이어 읽을 수 없다.
    Result<bool> Read(String& message) noexcept;

    // 메시지 하나를 쓴다. 상대가 읽지 않으면 기다린다. 실패: 상한을 넘으면 InvalidArgument, 상대가
    // 닫았거나 Shutdown했으면 Cancelled.
    Result<void> Write(StringView message) noexcept;

    // 진행 중인 Read·Write를 끝낸다(다른 스레드에서 불러도 된다).
    void Shutdown() noexcept {
        channel_.Shutdown();
    }

    void Close() noexcept {
        channel_.Close();
    }

private:
    friend class DebugLinkServer;

    // 채널만 잇는다(인사는 Greet다).
    Result<void> Open(uint32 process, uint32 timeoutMilliseconds) noexcept;
    // 인사를 주고받는다. query는 누구인지만 묻는 것이다.
    Result<void> Greet(bool query, DebugLinkPeer& game) noexcept;
    // bytes를 모두 읽는다. 첫 byte 전에 끝났으면 false다.
    Result<bool> ReadAll(void* data, usize bytes) noexcept;

    platform::LocalConnection channel_;
};

// 디버거를 받을 수 있는 프로세스의 ID를 out에 둔다(이전 내용은 지운다). 실패: 지원하지 않는
// 플랫폼은 Unsupported, 할당 실패는 OutOfMemory, 그 밖은 파일 오류의 코드.
ROCKS_SPARKSDEBUGLINK_API Result<void> EnumerateDebugProcesses(Array<uint32>& out) noexcept;

} // namespace rocks::sparks

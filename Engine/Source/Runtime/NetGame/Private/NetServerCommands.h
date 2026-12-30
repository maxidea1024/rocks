#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Gameplay/ServerCommandHandler.h>
#include <NetBase/NetMemory.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::net {

class NetServerHost;
class NetSessionPlayer;
struct NetHostShared;

// 접속한 사람이 보낸 콘솔 줄을 돌리고 답한다(Docs/Design/GameNetworking 8.18절). 권한은 확인된
// 계정의 NetAuthAdmin·NetAuthDeveloper다. 줄은 콘솔의 대기열에서 돌므로 답은 나중에 간다. 돌린
// 것과 거절한 것을 모두 LogNetAudit에 남긴다. 권한이 없는 계정의 것만 접속자마다
// RefusalReportNs에 하나를 적고 나머지는 수를 적는다. 아무나 감사 기록을 채울 수 있기 때문이다.
class NetServerCommands final : public ServerCommandHandler {
public:
    // 접속자마다 끝나지 않았거나 답이 나가지 않은 줄의 상한이다. 뒤의 것은 거절의 답까지 센
    // 상한이고, 넘으면 답하지 않는다.
    static constexpr usize MaxLines = 8;
    static constexpr usize MaxReplies = 16;
    static constexpr uint64 RefusalReportNs = 10'000'000'000;

    // 둘 다 이것보다 오래 산다.
    NetServerCommands(NetServerHost& host, NetHostShared& shared) noexcept
        : host_(host), shared_(shared) {
    }

    ~NetServerCommands();
    NetServerCommands(const NetServerCommands&) = delete;
    NetServerCommands& operator=(const NetServerCommands&) = delete;

    void Attach(World& world) noexcept;
    // 답하지 않은 줄을 잊는다. 이미 대기열에 든 줄은 그대로 돈다. 붙지 않았으면 아무것도 하지
    // 않는다.
    void Detach() noexcept;

    void OnServerCommand(ObjectHandle controller, StringView line) noexcept override;

    // 끝난 줄의 답을 보낸다. 송신 단계에서 복제가 상태를 담기 앞에 부른다.
    void SendReplies() noexcept;

private:
    // 줄 하나의 출력이다. 콘솔이 쥔 sink가 쓰고, 없어지면서 끝났다고 적는다.
    struct Reply {
        String text{NetAllocator()};
        bool cut = false;
        bool finished = false;
    };

    class Sink;

    struct Line {
        uint32 connection = 0;
        SharedPtr<Reply> reply;
    };

    // 권한이 없는 접속자의 거절을 마지막으로 적은 때와 그 뒤의 수다.
    struct Refused {
        uint32 connection = 0;
        uint32 quiet = 0;
        uint64 loggedNs = 0;
    };

    // 참이면 이 거절을 적는다. 거짓이면 세어 두었다.
    bool ShouldLogRefused(uint32 connection) noexcept;
    // 때가 되었거나 나간 접속자의, 적지 않은 수를 적는다. all이면 모두 적고 비운다.
    void ReportRefused(bool all) noexcept;
    // 빈 글이면 돌려도 된다. 아니면 거절하는 까닭이다.
    StringView Refusal(const NetSessionPlayer& player, StringView line) const noexcept;
    usize CountLines(uint32 connection) const noexcept;
    Result<void> TryRun(const NetSessionPlayer& player, ObjectHandle controller, StringView line,
                        StringView& outcome) noexcept;
    void Refuse(uint32 connection, StringView why) noexcept;
    bool IsFirst(usize index) const noexcept;
    // 참이면 이 줄은 끝났다.
    bool TryAnswer(const Line& line) noexcept;

    NetServerHost& host_;
    NetHostShared& shared_;
    World* world_ = nullptr;
    Array<Line> lines_{NetAllocator()};
    Array<Refused> refused_{NetAllocator()};
};

} // namespace rocks::net

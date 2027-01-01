#pragma once

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetWatchedClock.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetRpcStallLimit.h>

namespace rocks::net {

// 신뢰 RPC 하나가 지금 무엇을 기다리는지다(Docs/Design/GameNetworking 8.19절). net.object와 막힘
// 경고가 함께 쓴다.
enum class NetRpcWait : uint8 {
    // 보내는 쪽
    Send,        // 패킷에 실을 차례
    Confirm,     // 보냈다. 상대가 받았다는 소식
    Argument,    // 인자가 가리키는 객체가 상대에게 생기기
    Create,      // 받을 객체나 그 부분이 상대에게 생기기
    Paused,      // 상대의 범위에 다시 들어오기
    Blocked,     // 객체의 상태가 너무 커서 갈 수 없다
    Settle,      // 앞에 보낸 패킷이나 메시지의 결말
    End,         // 객체의 끝을 알리는 레코드가 확정되기
    LargeTurn,   // 큰 메시지의 차례와 자리
    PlayerStart, // 서버가 이 플레이어를 시작시키기
    // 두 쪽
    Behind, // 같은 객체의 앞의 것이 돌거나 확정되기
    // 받는 쪽
    Earlier, // 아직 오지 않은 앞의 순번
    Start,   // 대상이 만들어지고 시작하기
    Rate,    // 빈도 한도
    Memory,  // 메모리나 자리
};

StringView NetRpcWaitText(NetRpcWait wait) noexcept;

// 흐름의 맨 앞이 얼마나 오래 그대로인지 본다. 흐름이나 호출마다 하나다.
class NetRpcHeadWatch {
public:
    static constexpr uint64 LimitNs = 5'000'000'000;

    // head는 지금 맨 앞의 것의 순번이다. 그것이 맨 앞이 된 지 LimitNs가 지났으면 참이다. 같은
    // 앞에는 한 번만 참이다. nowNs는 줄지 않는다. 자기 차례마다 부른다: 이쪽이 멈춰 있던 시간은
    // LimitNs에 세지 않는다.
    bool Note(uint16 head, uint64 nowNs) noexcept {
        clock_.Update(nowNs);
        if (!watching_ || head != head_) {
            watching_ = true;
            told_ = false;
            head_ = head;
            sinceNs_ = nowNs;
            since_ = clock_.Now();
            return false;
        }

        const bool stuck = !told_ && clock_.Now().NsSince(since_) >= LimitNs;
        told_ = told_ || stuck;
        return stuck;
    }

    // 비었거나 순번이 처음으로 돌아갔다. 버린 순번을 다시 쓸 때도 부른다.
    void Reset() noexcept {
        watching_ = false;
    }

    // head가 맨 앞이 된 지 얼마나 되었는지다. 멈춰 있던 시간도 든다(표시용). 그 뒤로 Note가 보지
    // 않았으면 0이다.
    uint64 WaitedNs(uint16 head, uint64 nowNs) const noexcept {
        return watching_ && head == head_ && nowNs > sinceNs_ ? nowNs - sinceNs_ : 0;
    }

private:
    NetWatchedClock clock_;
    NetWatchedTime since_;
    uint64 sinceNs_ = 0; // 표시에 쓴다
    uint16 head_ = 0;
    bool watching_ = false;
    bool told_ = false;
};

// 막힌 흐름 하나의 경고에 쓰는 것이다.
struct NetRpcStall {
    NetObjectId object{};
    StringView rpc{}; // 비었으면 버려서 순번만 남은 것이다
    NetRpcWait wait = NetRpcWait::Send;
    uint64 waitedNs = 0;
    usize count = 0; // 맨 앞까지 센, 같은 흐름에 남은 수다
};

// connection이 0이면 서버와의 연결이다. received면 받아서 돌리지 못한 것이다.
void WarnNetRpcStall(const NetRpcStall& stall, uint32 connection, bool received,
                     uint64 quiet) noexcept;
void WarnNetRpcStalls(uint32 connection, bool received, uint64 quiet) noexcept;

// 흐름 하나의 RPC를 MaxShown개까지 이어 쓴다: "38 Door::Open (sent, not confirmed), 39 Door::Shut
// (behind the one before), 3 more". 순번이 없는 것(비신뢰)은 이름만 쓴다.
class NetRpcWaitList {
public:
    static constexpr usize MaxShown = 8;

    explicit NetRpcWaitList(StringBuilderBase& out) noexcept : out_(out) {
    }

    // name이 비었으면 버려서 순번만 남은 것이다.
    void Add(uint16 sequence, StringView name, NetRpcWait wait) noexcept;
    void AddUnreliable(StringView name) noexcept;
    // 쓰지 않은 수를 쓴다. 하나도 없었으면 "nothing"이다.
    void Finish() noexcept;

private:
    bool Begin() noexcept;

    StringBuilderBase& out_;
    usize count_ = 0;
};

// 한 RPC가 남아 있는 흐름을 한 줄씩, MaxShown개까지 쓴다(net.rpcs Door::Open).
class NetRpcWaitingStreams {
public:
    static constexpr usize MaxShown = 8;

    explicit NetRpcWaitingStreams(StringBuilderBase& out) noexcept : out_(out) {
    }

    // connection은 보일 번호다. 0이면 쓰지 않는다. count가 0이면 아무것도 하지 않는다. first는 그
    // 가운데 맨 앞의 것이 기다리는 것이다.
    void Add(uint32 connection, NetObjectId object, usize count, NetRpcWait first) noexcept;
    void Finish() noexcept;

private:
    StringBuilderBase& out_;
    usize streams_ = 0;
};

} // namespace rocks::net

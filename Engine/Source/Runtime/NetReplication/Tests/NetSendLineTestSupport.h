#pragma once

#include "NetRpcEventTestSupport.h"

// 몇 패스에 한 패킷만 나가는 회선이다. 무엇이 몇 패킷 만에 도착하는지
// 잰다(Docs/Design/GameNetworking 7.18·7.19절). 신뢰 메시지는 NetConnection과 같은 차례로 패킷의
// 앞이나 뒤에 싣는다. 구현은 NetSendLineTestSupport.cpp에 있다.
namespace rocks::net::test {

// 가장 큰 패킷이다. 3은 frame의 머리다.
inline constexpr usize LinePacketBytes = TestLeadingBytes + 3 + NetGuaranteedContentBytes;

struct LineDesc {
    // 이만큼의 패스마다 패킷 하나다.
    uint32 gap = 1;
    uint32 packets = 1; // 그 패스에 나가는 패킷의 상한이다
    // 0이 아니면 gap과 packets 대신이다. 패스마다 이만큼 모으고, 남은 것이 있으면 나간다. 큰 패킷
    // 하나만큼까지 모인다.
    uint32 rate = 0;
    // 패킷의 결말을 이만큼의 패스 뒤에 안다.
    uint32 lag = 0;
    double loss = 0.0;
    // 패킷 하나에 적을 수 있는 항목이다. 확인을 기다리는 것이 많으면 적어진다.
    usize items = TestLedgerItems;
    // 신뢰 메시지의 몫이다(net.reliable.tick_share).
    uint32 messageShare = 50;
    uint64 seed = 1;
    RpcEventBedDesc bed{};
};

struct LineObjectDesc {
    // 바뀔 때마다 이만큼을 통째로 보낸다. 레코드는 이것보다 몇 byte 크다.
    usize bytes = 0;
    int32 owner = -1;
    int32 controller = -1;
    NetObjectFilter filter = NetObjectFilter::Always;
    NetRequired required = NetRequired::None;
    NetObjectSchedule schedule{};
};

class SendLine {
public:
    static constexpr usize NoObject = ~usize{0};

    explicit SendLine(ReplicationTypes& types, const LineDesc& desc = {}) noexcept;

    // 상태가 큰 루트에 RPC를 부르는 부분이 달렸다.
    struct Object {
        RootRef<reflection_fixture::ReplicatedBulk> root;
        RootRef<reflection_fixture::RpcEvents> part;
        NetObjectId id{};
        usize bytes = 0;
        int32 stamp = 0; // 마지막으로 쓴 값
        int32 seen = 0;  // 받는 쪽에 있는 값
        uint32 lastPacket = 0;
        uint32 lastPass = 0;
        // 받는 쪽의 값이 바뀐 수와, 그 사이의 가장 긴 간격이다. 상한은 WaitedPackets로 본다.
        uint32 arrivals = 0;
        uint32 worstPackets = 0;
        uint32 worstPasses = 0;
    };

    // 번호를 돌려준다. At으로 읽는다.
    usize Add(const LineObjectDesc& desc = {}) noexcept;

    Object& At(usize at) noexcept {
        return objects_[at];
    }

    usize Count() const noexcept {
        return objects_.Size();
    }

    // 상태를 통째로 바꾼다.
    void Touch(usize at) noexcept;
    // bytes 크기의 신뢰 RPC를 부른다.
    void Call(usize at, usize bytes) noexcept;
    // bytes 크기의 비신뢰 RPC를 부른다.
    void Spray(usize at, usize bytes) noexcept;
    // 이 연결은 받지 않는 필드만 바꾼다.
    void Whisper(usize at) noexcept;
    void Destroy(usize at) noexcept;
    // 다음 패킷부터 갈 신뢰 메시지 하나다.
    void Tell(usize bytes) noexcept;

    // 지금 것을 모두 보내고 재던 것을 지운다. 이 뒤부터 회선이 좁다.
    void Settle() noexcept;
    // 재던 것만 지운다.
    void Restart() noexcept;
    // 새 단계 하나다. 차례면 패킷이 나간다.
    void Step() noexcept;

    bool HasArrived(usize at) noexcept {
        return objects_[at].seen == objects_[at].stamp;
    }

    // 받는 쪽의 값이 바뀌지 않은 가장 긴 동안이다. 지금 기다리는 것도 센다.
    uint32 WaitedPackets(usize at) noexcept {
        const uint32 now = packets - objects_[at].lastPacket;
        return objects_[at].worstPackets > now ? objects_[at].worstPackets : now;
    }

    // 받는 쪽에 없다.
    bool IsGone(usize at) noexcept {
        return bed.Client().Get<reflection_fixture::ReplicatedBulk>(objects_[at].id) == nullptr;
    }

    // 받는 쪽에서 돈 이 객체의 RPC의 수다.
    usize Heard(usize at) noexcept;
    // 그 가운데 크기가 bytes인 것의 수다.
    uint32 HeardOf(usize at, usize bytes) noexcept;

    NetServerReplication& Server() noexcept {
        return bed.server.replication;
    }

    RpcEventBed bed;
    LineDesc line;
    uint32 passes = 0;
    uint32 packets = 0;
    // 이 객체의 레코드가 든 다음 패킷을 잃는다. 잃으면 NoObject로 돌아온다.
    usize dropWith = NoObject;
    // 메시지로 간 레코드의 수다.
    uint32 large = 0;
    // 아직 보내지 못한 신뢰 메시지의 byte 수와, 그것이 State보다 뒤에 실린 패킷의 수다.
    usize told = 0;
    uint32 wholePackets = 0;
    // 마지막 패킷이다.
    TestPacket packet;
    usize messageBytes = 0; // 그 안의 신뢰 메시지다
    usize stateItems = 0;   // 그 안의 항목이다

private:
    struct Flight {
        TestPacket packet;
        uint32 pass = 0;
        bool arrived = true;
    };

    void SendPackets() noexcept;
    void SendPacket() noexcept;
    void WriteLine() noexcept;
    void ResolveUntil(uint32 pass) noexcept;
    void Look() noexcept;

    Array<Object> objects_;
    Array<Flight> flights_;
    TestMessages messages_;
    RandomStream random_;
    // 아직 다 보내지 못한 메시지마다 남은 byte 수다.
    Array<usize> told_;
    // 메시지가 쓸 수 있는 byte 수다. 패킷마다 몫만큼 찬다.
    int64 share_ = 0;
    int64 budget_ = 0; // LineDesc::rate로 모은 것이다
};

} // namespace rocks::net::test

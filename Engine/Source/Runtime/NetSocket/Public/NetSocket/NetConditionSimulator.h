#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetStatBlock.h>
#include <NetSocket/NetSimulation.h>

namespace rocks::net {

struct NetHeldPacket;

// 소켓에 나쁜 망 조건을 흉내 낸다(Docs/Design/GameNetworking 10.9절). NetSocket이 하나씩 갖고 있고
// Simulator()로 꺼내 쓴다. 조건이 없으면 소켓은 이것을 거치지 않는다.
//
// 결과는 seed로 정해진다. 난수는 방향·상대마다 다른 stream이고 패킷마다 같은 수를 뽑으므로, 한
// 항목의 값을 바꿔도 다른 항목의 결과(어느 패킷이 사라지는지)는 그대로다.
//
// 스스로 도는 스레드는 없다. 붙잡은 패킷은 그 소켓의 다음 송신·수신·대기 때 나간다.
//
// 사용 예:
//   NetConditionSimulator* simulator = socket.Simulator();
//   if (simulator != nullptr) {
//       simulator->SetSeed(42);
//       simulator->SetConditions(NetSimulationPresetConditions(NetSimulationPreset::Mobile));
//   }
//
// 아무 스레드에서나 부른다. 설정은 다음에 지나가는 패킷부터 적용된다.
class ROCKS_NETSOCKET_API NetConditionSimulator {
public:
    NetConditionSimulator() noexcept;
    ~NetConditionSimulator() noexcept;

    NetConditionSimulator(const NetConditionSimulator&) = delete;
    NetConditionSimulator& operator=(const NetConditionSimulator&) = delete;

    // NetSocket이 만들 때 부른다. 오류: OutOfMemory.
    Result<void> TryInitialize() noexcept;

    // 난수를 다시 시작한다. 같은 seed와 같은 패킷 순서면 결과가 같다.
    void SetSeed(uint64 seed) noexcept;

    // 상대별 조건이 없는 모든 상대에 적용한다. 기본값을 넣으면 꺼진다.
    void SetConditions(const NetSimulationConditions& conditions) noexcept;
    NetSimulationConditions Conditions() const noexcept;

    // 이 상대에게만 다른 조건을 건다(전체 조건을 대신한다). 오류: OutOfMemory.
    Result<void> TrySetPeerConditions(const NetAddress& peer,
                                      const NetSimulationConditions& conditions) noexcept;
    void ClearPeerConditions(const NetAddress& peer) noexcept;

    // untilNs(소켓의 NowNs 시간축)까지 아무것도 내보내지 않는다. 그동안의 패킷은 쌓였다가 한꺼번에
    // 나간다(hitch, 짧은 단절).
    void FreezeUntil(uint64 untilNs) noexcept;

    // 붙잡고 있는 패킷 수다.
    uint32 HeldCount() const noexcept;

    struct State;

private:
    friend class NetSocket;

    enum class Flow : uint8 {
        Incoming,
        Outgoing
    };

    static constexpr usize FlowCount = 2;

    // 소켓이 이것을 거쳐야 하는지다.
    bool IsActive() const noexcept;

    // 패킷 하나를 넣는다. 버린 것은 stats에 센다.
    void Submit(Flow flow, const NetAddress& peer, Span<const uint8> bytes, uint64 nowNs,
                NetStatBlock& stats) noexcept;

    // 내보낼 때가 된 가장 이른 패킷을 뺀다. 없으면 null이다. 쓴 뒤 Recycle하거나, 보내지 못했으면
    // PutBack으로 제자리에 돌려놓는다.
    NetHeldPacket* TakeDue(Flow flow, uint64 nowNs) noexcept;
    void Recycle(NetHeldPacket& packet) noexcept;
    void PutBack(Flow flow, NetHeldPacket& packet) noexcept;

    // 다음에 내보낼 시각이다. 없으면 가장 큰 값이다.
    uint64 NextDueNs() const noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks::net

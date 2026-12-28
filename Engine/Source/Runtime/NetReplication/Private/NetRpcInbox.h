#pragma once

#include "NetRpcReferences.h"
#include "NetRpcWire.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcStallLimit.h>

namespace rocks::net {

class NetStatBlock;
enum class NetRpcWait : uint8;

// 레코드에 붙어 온 RPC를 순서대로 모아 돌린다(Docs/Design/GameNetworking 8.15절).
// NetClientReplication이 갖고 부른다. 객체의 자리(index)마다 흐름이 하나이고 대기열은 모두 함께
// 쓴다.
//
// 번호를 비워도 객체가 남으면(Keep) 돌릴 차례인 것은 그 객체에 묶여 남는다. 이미 받았다고 알린
// 것이라 잃지 않는다.
//
// 레코드 하나는 두 걸음이다. Read는 다 읽고 자리를 잡아 두며 아무것도 받은 것으로 적지 않는다.
// 레코드가 온전하면 Accept가 적는다. Accept는 실패하지 않는다.
class NetRpcInbox {
public:
    // 루트 하나가 돌지 못하고 쌓을 수 있는 신뢰 RPC다. 이미 받았다고 알린 것이라 버릴 수 없으므로
    // 넘으면 접속을 닫는다. byte는 풀어 놓은 인자의 메모리다.
    static constexpr usize MaxQueuedCalls = 1024;
    static constexpr usize MaxQueuedBytes = 256 * 1024;
    // 큰 인자(8.17절)는 하나가 위의 상한을 채울 수 있어 따로 센다. 64 KiB의 bool은 풀면 512 KiB다.
    static constexpr usize MaxQueuedLargeBytes = 8 * 1024 * 1024;
    // 루트 하나의 비신뢰 RPC다. NetStarted가 오지 않는 동안 쌓이지 않게 한다. 넘는 것은 버린다.
    static constexpr usize MaxUnreliable = 64;

    // owner의 references_가 있어야 한다. 모두 이것보다 오래 산다.
    explicit NetRpcInbox(NetClientReplication& owner) noexcept;
    ~NetRpcInbox();
    NetRpcInbox(const NetRpcInbox&) = delete;
    NetRpcInbox& operator=(const NetRpcInbox&) = delete;

    // 다음 호출부터 셀 곳이다. null이면 세지 않는다.
    void SetStats(NetStatBlock* stats) noexcept {
        stats_ = stats;
    }

    // 레코드의 끝(rpcs)을 읽는다. slot이 null이면 어느 객체의 것인지 모르는 레코드다. 읽어서
    // 버리고(no_object) 흐름을 건드리지 않는다. 오류: OutOfMemory면 레코드를 받지 않은 것으로 하고
    // 다시 받는다. 그 밖의 것은 상대의 잘못이다.
    Result<void> Read(NetBitReader& reader, uint32 index, const NetClientReplication::Slot* slot,
                      uint64 serverTick) noexcept;
    // 메시지로 온 것 하나를 읽고 받는다(8.17절). reader는 인자의 처음이다. slot이 null이면 이쪽에
    // 없는 객체다. 오류는 Read와 같다.
    Result<void> ReadLarge(NetBitReader& reader, const NetRpcItem& item,
                           const NetClientReplication::Slot* slot, uint64 serverTick) noexcept;
    // 방금 읽은 것을 받는다. 레코드가 틀렸으면 부르지 않는다.
    void Accept(uint32 index) noexcept;

    // 흐름의 회차가 바뀌었다. 순번이 처음으로 돌아가고, 앞을 기다리던 것은 버린다. 차례가 된 것은
    // 그대로 돈다.
    void Restart(uint32 index) noexcept;
    // 이 자리의 객체가 없어졌다. 남은 것을 버린다.
    void Remove(uint32 index, NetRpcDrop why) noexcept;
    // 이 자리는 비지만 객체는 이쪽에 남는다. 돌릴 차례인 것을 객체에 묶어 둔다. slot의 상태를
    // 버리기 앞에 부른다. 이 객체에 남은 것이 있으면, 곧 앞의 번호로 받은 것까지, 참이다.
    // dropsParts면 그것이 다 돈 뒤에 부분을 놓는다(NetObjectHost::DropKeptParts).
    bool Keep(uint32 index, const NetClientReplication::Slot& slot, bool dropsParts) noexcept;
    void Clear(NetRpcDrop why) noexcept;
    // 남은 것을 버리고, 그 뒤에 오는 것도 이 까닭으로 버린다. Clear로 푼다. 본문 안에서 부르면 그
    // 본문이 끝난 뒤부터다.
    void Stop(NetRpcDrop why) noexcept;

    // 이 객체에 돌릴 차례인 것이 남았는지다. 같은 객체가 앞의 번호로 받은 것도 센다.
    bool HasCalls(uint32 index, const NetClientReplication::Slot& slot) const noexcept;
    // 그 가운데 마지막 Run에서 메모리가 없어 돌지 못한 신뢰 RPC가 있는지다.
    bool IsStarved(uint32 index, const NetClientReplication::Slot& slot) const noexcept;

    // 받은 순서로 돌린다. 게임 코드가 돈다. 대상이 시작하기를 기다리는 것은 남는다. last면 이번
    // 프레임의 마지막이라 비신뢰 RPC는 남기지 않는다.
    void Run(bool last) noexcept;

    // 상한을 넘었다. 이제 아무것도 돌리지 않는다(Stop). Clear로 푼다.
    bool HasOverflowed() const noexcept {
        return overflowed_;
    }

    usize QueuedCount() const noexcept {
        return queue_.Size();
    }

    usize HeldCount() const noexcept {
        return heldCount_;
    }

    // 돌지 못하고 맨 앞에 오래 남은 것을 알린다. 프레임마다 한 번 부른다. nowNs는 줄지 않는다.
    void NoteStalls(uint64 nowNs) noexcept;
    // object의 흐름을 한 줄로 쓴다(net.object). 온 적이 없으면 쓰지 않는다. nowNs는 NoteStalls의
    // 것과 같은 시계다.
    void DescribeStream(NetObjectId object, uint64 nowNs, StringBuilderBase& out) const noexcept;
    // 이 RPC가 남은 흐름을 한 줄씩 쓴다.
    void DescribeWaiting(const Guid& rpc, StringBuilderBase& out) const noexcept;

private:
    struct Call;
    struct Held;
    struct Flow;
    // 레코드에서 읽은 것 하나다.
    struct Arrived {
        NetObjectReference target{};
        uint16 sequence = 0;
        bool reliable = false;
        bool live = false;
        bool received = false; // 이미 받은 순번이다
        NetRpcDrop drop = NetRpcDrop::None;
        const NetRpcSchema* rpc = nullptr; // 어떤 RPC인지 모르면 null이다
        UniquePtr<Call> call{};
    };

    enum class Readiness : uint8;

    Flow* FindFlow(uint32 index) const noexcept;
    Result<void> ReadCall(NetBitReader& reader, const NetRpcItem& item, uint32 index,
                          const NetClientReplication::Slot& slot, uint64 serverTick,
                          Arrived& arrived) noexcept;
    // Accept가 쓸 자리를 모두 잡는다.
    Result<void> TryReserve(uint32 index, const NetClientReplication::Slot& slot) noexcept;
    void AcceptOne(Flow* flow, Arrived& arrived) noexcept;
    // 신뢰 RPC 하나를 흐름에 넣을 수 있는지다. 아니면 넘친 것으로 적고 알린다.
    bool HasRoom(const Flow& flow, const Call& call) noexcept;
    void Enqueue(Flow& flow, UniquePtr<Call> call) noexcept;
    void DropHeld(Flow& flow, NetRpcDrop why) noexcept;
    // 끝났으면 참이다. 거짓이면 대기열에 남는다.
    bool TryRun(const Call& call, Flow& flow, bool last) noexcept;
    Readiness Ask(const Call& call, ObjectHandle& object) const noexcept;
    // 지금 slot의 부분을 flow에 적는다. 실패하지 않는다.
    void NoteParts(Flow& flow, const NetClientReplication::Slot& slot) const noexcept;
    ObjectHandle RootOf(const Call& call) const noexcept;
    // 아직 만들지 않았으면 null이다.
    ObjectHandle RootOf(const NetClientReplication::Slot& slot) const noexcept;
    // 같은 객체가 앞의 번호로 받은 것이 이번 Run에서 돌지 못했다.
    bool IsBehindKept(const Call& call) const noexcept;
    // root에 묶인 흐름 가운데 test(flow)가 참인 것이 있는지다.
    template <class Test>
    bool AnyKept(ObjectHandle root, Test&& test) const noexcept;
    // kept_[at]을 끝낸다. 같은 객체의 마지막이면 쥐고 있던 부분을 놓는다.
    void EndKept(usize at) noexcept;
    // 마지막 Run에서 돌지 못한 까닭이다. isFirst면 이 흐름의 맨 앞이다.
    NetRpcWait WaitOf(const Call& call, bool isFirst) const noexcept;
    Readiness AskHost(ObjectHandle root, ObjectHandle object) const noexcept;
    // later면 메모리가 없어 본문을 부르지 못했다.
    NetRpcDrop Invoke(const Call& call, ObjectHandle object, bool& later) noexcept;
    void Count(const NetStat& stat) noexcept;
    // rpc가 null이면 어떤 RPC인지 모르는 것이다. World의 합에만 든다.
    // 통계와 RPC마다의 수와 로그에 함께 적는다. 어떤 RPC인지 모르면 rpc가 null이다.
    void CountDrop(NetRpcDrop why, const NetRpcSchema* rpc, const NetRpcLogLine& line) noexcept;
    void CountDrop(NetRpcDrop why, const Call& call) noexcept;
    NetRpcLogLine LineOf(const Call& call) noexcept;
    void CountReceived(const NetRpcSchema* rpc) noexcept;
    void PublishGauges() noexcept;

    NetClientReplication* owner_;
    NetRpcInboxReferences references_;
    NetStatBlock* stats_ = nullptr;
    HashMap<uint32, UniquePtr<Flow>> flows_; // 객체의 자리로 찾는다
    // 번호를 비운 객체의 흐름이다. 대기열이 비면 없앤다. 자리는 flows_에 더할 때 잡는다.
    Array<UniquePtr<Flow>> kept_;
    Array<UniquePtr<Call>> queue_; // 받은 순서. 흐름이 언제나 있다
    Array<Arrived> read_;          // Read가 채우고 Accept가 비운다
    // 적을 메모리도 없던 비신뢰 RPC다.
    uint32 lost_ = 0;
    usize heldCount_ = 0;
    uint64 runs_ = 0;
    uint64 stallPasses_ = 0;
    NetRpcStallLimit stalls_{};
    bool known_ = false;                    // 방금 읽은 것이 이 자리의 객체의 것이다
    NetRpcDrop stopped_ = NetRpcDrop::None; // None이 아니면 받지 않는다
    bool overflowed_ = false;
    bool running_ = false;
};

} // namespace rocks::net

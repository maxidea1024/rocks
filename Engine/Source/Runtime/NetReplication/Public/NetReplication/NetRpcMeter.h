#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NetReplication/NetRpc.h>
#include <NetReplication/NetRpcStats.h>

namespace rocks::net {

class NetSchemaTable;
struct NetRpcSchema;

// RPC마다 따로 세는 것이다. 버린 것은 AddDrop이 까닭마다 센다.
enum class NetRpcTally : uint8 {
    Called,         // 부른 수
    Local,          // 이쪽에서 바로 돈 수
    Enqueued,       // 받을 연결마다 하나씩
    Confirmed,      // 상대가 받은 것을 안 신뢰 RPC
    UnreliableSent, // 실어 보낸 비신뢰 RPC
    Resent,         // 다시 실은 수
    SentBytes,      // 실은 인자의 byte. 다시 실은 것도 든다
    Received,       // 처음 온 것
    Executed,       // 본문을 부른 것
    Count,
};

// 연결의 패킷을 쓰는 작업 하나가 RPC마다 센 것이다(Docs/Design/GameNetworking 7.35절). 함께 도는
// 작업이 NetRpcMeter 하나를 같이 고치지 않게 한다. TryPrepare가 만들고 AddTo로 적고 Take가 더한다.
class ROCKS_NETREPLICATION_API NetRpcSentCounts {
public:
    NetRpcSentCounts() noexcept;

private:
    friend class NetRpcMeter;

    struct Row {
        uint64 counts[static_cast<usize>(NetRpcTally::Count)] = {};
    };

    Array<Row> rows_;
    bool isUsed_ = false;
};

// World 하나에서 RPC마다 무엇이 얼마나 있었는지 센다(Docs/Design/GameNetworking 8.19절 — net.rpcs).
// 뜻은 같은 이름의 통계와 같다. 상속한 RPC는 부른 클래스와 무관하게 한 칸이다.
//
// 사용 예:
//   meter.Add(rpc.function->id, NetRpcTally::Executed);
//   meter.AddDrop(rpc.function->id, NetRpcStage::Receive, NetRpcDrop::Rate);
//   meter.Describe("Door::Open", text);
class ROCKS_NETREPLICATION_API NetRpcMeter {
public:
    static constexpr usize MaxLines = 40;

    NetRpcMeter() noexcept;

    // table의 RPC마다 칸을 만든다. 만든 뒤에 다시 부르면 그대로 둔다. table의 schema는 이것보다
    // 오래 살아야 한다. 오류: OutOfMemory(다시 불러도 된다).
    Result<void> TryInitialize(const NetSchemaTable& table) noexcept;

    // rpc는 함수의 안정 ID(FunctionSchema::id)다. 표에 없는 RPC는 세지 않는다.
    void Add(const Guid& rpc, NetRpcTally what, uint64 count = 1) noexcept;
    void AddDrop(const Guid& rpc, NetRpcStage stage, NetRpcDrop why, uint64 count = 1) noexcept;
    // counts에 이 표의 칸을 만든다. TryInitialize 뒤에 부른다. 오류: OutOfMemory.
    Result<void> TryPrepare(NetRpcSentCounts& counts) const noexcept;
    // Add와 같되 counts에 적는다. 이 표를 바꾸지 않으므로 여러 작업이 함께 불러도 된다.
    void AddTo(NetRpcSentCounts& counts, const Guid& rpc, NetRpcTally what,
               uint64 count = 1) const noexcept;
    // counts를 더하고 비운다.
    void Take(NetRpcSentCounts& counts) noexcept;
    // 부른 뒤 빈도의 bucket을 얼마나 썼는지다. 1이면 다 썼다. 가장 큰 값만 남는다.
    void NoteRate(const Guid& rpc, double used) noexcept;

    uint64 Total(const Guid& rpc, NetRpcTally what) const noexcept;
    uint64 Drops(const Guid& rpc, NetRpcStage stage, NetRpcDrop why) const noexcept;
    // 모든 RPC의 합이다. 어떤 RPC인지 모르는 것은 통계에만 있으므로, 통계에서 이것을 빼면 그 수다.
    uint64 Sum(NetRpcTally what) const noexcept;
    uint64 SumDrops(NetRpcStage stage, NetRpcDrop why) const noexcept;

    // name이 비었으면 한 번이라도 불리거나 받은 RPC를 한 줄씩, 많은 것부터 쓴다. 아니면 이름이
    // name으로 시작하는 RPC마다 까닭별 수까지 쓴다. visit는 그 RPC의 글 뒤에 더 쓸 것이다. null이면
    // 쓰지 않는다. 그런 RPC가 없으면 NotFound다. 이름이 비었을 때 maxLines줄을 넘은 것은 수만 쓴다.
    // 오류: NotFound, OutOfMemory, out의 것.
    using Visit = void (*)(const NetRpcSchema& rpc, StringBuilderBase& out, void* user) noexcept;
    Result<void> Describe(StringView name, StringBuilderBase& out, Visit visit = nullptr,
                          void* user = nullptr, usize maxLines = MaxLines) const noexcept;

private:
    static constexpr usize StageCount = 3;
    static constexpr usize DropCount = static_cast<usize>(NetRpcDrop::WorldEnded) + 1;

    struct Row {
        const NetRpcSchema* rpc = nullptr;
        uint64 counts[static_cast<usize>(NetRpcTally::Count)] = {};
        uint64 drops[StageCount][DropCount] = {};
        double rate = 0.0; // 빈도 한도에 가장 가까이 간 비율

        uint64 Of(NetRpcTally what) const noexcept {
            return counts[static_cast<usize>(what)];
        }

        uint64 Dropped(NetRpcStage stage) const noexcept;
        uint64 Traffic() const noexcept;
        bool IsUsed() const noexcept;
    };

    Row* Find(const Guid& rpc) noexcept;
    const Row* Find(const Guid& rpc) const noexcept;
    static void WriteRow(const Row& row, StringBuilderBase& out) noexcept;
    static void WriteDetail(const Row& row, StringBuilderBase& out) noexcept;

    Array<Row> rows_;
    HashMap<Guid, uint32> indices_; // 함수의 안정 ID → rows_의 자리
    bool isReady_ = false;
};

} // namespace rocks::net

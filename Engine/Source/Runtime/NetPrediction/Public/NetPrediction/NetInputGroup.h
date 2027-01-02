#pragma once

#include <NetBase/NetTick.h>
#include <NetPrediction/NetInputPieces.h>

namespace rocks::net {

// 스텝이 쓰는 입력이 어디에서 왔는지다.
enum class NetInputSource : uint8 {
    Neutral,  // 쓸 것이 없어 중립이다
    Received, // 그 tick의 것이다
    Repeated, // 앞 tick의 것이다. 눌림은 없다
};

// 지금까지 센 것이다. 구성원 하나의 입력마다 센다.
struct NetInputGroupCounts {
    uint64 repeated = 0;
    uint64 neutral = 0;
    uint64 movedEdges = 0; // 늦게 와서 뒤의 스텝에 준 눌림
    uint64 lostEdges = 0;  // 너무 늦어 버린 눌림
    uint64 rejected = 0;   // 타입과 맞지 않아 버린 조각. 상대의 잘못이다
};

// 묶음의 구성원마다 스텝 하나가 쓸 입력을 정한다(Docs/Design/GameNetworking 9.19·9.20절). 서버와
// 클라이언트가 같은 것을 쓴다.
//
// - 그 tick의 조각이 있으면 그것이다.
// - 없으면 가장 새로 받은 것에서 눌림만 뗀 것이다. maxRepeat tick보다 오래됐으면 중립이다.
// - 늦게 온 눌림은 딸린 값과 함께, 눌린 것이 없는 다음 스텝에 준다.
//
// 사용 예:
//   group.TryAdd(slot, schema);
//   group.Advance(tick, queue.Find(tick), context);       // 스텝마다
//   for (usize index = 0; index < group.Count(); ++index) {
//       group.At(index).schema->Store(group.StateOf(index), &input, context);
//   }
class ROCKS_NETPREDICTION_API NetInputGroup {
public:
    static constexpr uint32 DefaultMaxRepeat = 6;
    static constexpr uint32 MostRepeat = 16;

    struct Member {
        // 입력이 없는 구성원이면 null이다. 상태가 비어 있고 늘 Received다.
        SharedPtr<const NetInputSchema> schema;
        uint8 slot = 0;
        NetInputSource source = NetInputSource::Neutral;
        // 지금 상태의 눌림이 만들어진 tick이다. 옮긴 것이면 스텝의 tick보다 작다.
        NetTick edgeTick;
    };

    NetInputGroup() noexcept;

    // 넘겨 이어도 되는 tick 수다(net.input.max_repeat). MostRepeat에서 자른다.
    void SetMaxRepeat(uint32 ticks) noexcept;

    // 구성원 하나를 끝에 더한다. 입력이 없으면 schema가 null이다. 첫 조각이 올 때까지 중립이다.
    // 오류: 자리가 이미 있으면 AlreadyExists, NetMaxInputMembers나 NetMaxInputTickBits를 넘으면
    // CapacityExceeded, OutOfMemory.
    Result<void> TryAdd(uint8 slot, SharedPtr<const NetInputSchema> schema) noexcept;
    // 없으면 거짓이다. 남은 것의 차례는 그대로다.
    bool Remove(uint8 slot) noexcept;
    void Clear() noexcept;

    usize Count() const noexcept {
        return entries_.Size();
    }

    const Member& At(usize index) const noexcept {
        return entries_[index].member;
    }

    // 없으면 Count()다.
    usize Find(uint8 slot) const noexcept;

    // 마지막 Advance나 Capture가 정한 입력이다. 구성원이나 입력이 바뀌면 무효다.
    Span<const uint8> StateOf(usize index) const noexcept;

    // 스텝 하나의 입력을 정한다. pieces는 그 tick의 것이고 없으면 null이다.
    void Advance(NetTick tick, const NetInputPieces* pieces,
                 const NetValueContext& context) noexcept;

    // 이미 돌린 tick의 입력이 이제 왔다. next는 다음에 돌릴 tick이다.
    void AddLate(NetTick tick, NetTick next, const NetInputPieces& pieces,
                 const NetValueContext& context) noexcept;

    // 조종하는 쪽: 표본을 그 tick의 입력으로 삼는다. 오류: NetInputSchema::Capture의 것(그때 그
    // 구성원은 중립이다).
    Result<void> Capture(usize index, NetTick tick, const void* input,
                         const NetValueContext& context) noexcept;
    // 지금 입력을 모두 pieces에 담는다. 오류: OutOfMemory(그때 pieces는 비어 있다).
    Result<void> Record(NetInputPieces& pieces, const NetValueContext& context) const noexcept;

    const NetInputGroupCounts& Counts() const noexcept {
        return counts_;
    }

private:
    struct Entry {
        Member member;
        // 지금의 상태 하나와, 조각을 읽어 볼 자리 하나다.
        Array<uint64> cells;
        // 기다리는 눌림이다. tick 차례이고 heldTicks와 짝이다.
        Array<uint64> held;
        Array<NetTick> heldTicks;
        // 누르고 있는 값을 받은 tick이다.
        NetTick valueTick;
    };

    static uint32 BitsOf(const Member& member) noexcept;
    static Span<uint8> Cell(Entry& entry, usize index) noexcept;
    bool ReadPiece(Entry& entry, const NetInputPieces& pieces,
                   const NetValueContext& context) noexcept;
    void Hold(Entry& entry, NetTick tick) noexcept;
    void TakeHeld(Entry& entry, NetTick tick) noexcept;

    Array<Entry> entries_;
    NetInputGroupCounts counts_;
    uint32 maxRepeat_ = DefaultMaxRepeat;
    uint32 bits_ = 0;
};

} // namespace rocks::net

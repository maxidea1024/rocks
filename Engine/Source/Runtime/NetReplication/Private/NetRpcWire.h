#pragma once

#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetObjectReference.h>
#include <NetReplication/NetRpc.h>
#include <NetTransport/NetPacketWriter.h>
#include <Object/RpcTime.h>

// Rpc frame의 문법이다(Docs/Design/GameNetworking 8.16절). 쓰는 쪽과 읽는 쪽이 함께 쓴다.
//
//   Rpc  := worldEpoch(4) indexBits(5) (1 item)* 0
//   item := index generation(8) stream(8) reliable(1) [seq(6) live(1)] [time call]
//   time := same(1) | tick(32) [fraction(8) hasView(1) [behind(12) viewFraction(8)]]
//   call := part number(8) length(14) args(length bit)     // 비신뢰이거나 live일 때
//   part := added(1) (serial(16) | base(8))
//
// time은 부른 때다(9.26절). same이면 이 frame의 앞 항목의 것과 같고, tick이 0이면 뒤가 없다.
//
// State 레코드에 붙는 것은 객체와 회차를 레코드가 알려 주므로 싣지 않는다(8.15절).
//
//   rpcs   := (1 rpc)* 0
//   rpc    := reliable(1) [seq(6) live(1)] [part number(8) length args(length bit)]
//   part   := hasPart(1) [added(1) (serial(16) | base(8))]
//   length := long(1) (14 | 7)
//
// 둘 다에 들어가지 않는 신뢰 RPC는 제어 흐름의 메시지 하나로 간다(8.17절).
//
//   Message := kind(8) worldEpoch(4) indexBits(5) (serverTick(32) | time)
//              index generation(8) stream(8) seq(16) part number(8) length(20) args(length bit)
//
// serverTick은 서버가, time은 클라이언트가 보낼 때 있다. time에 same은 없다. 끝은 byte로 맞추고
// 남는 것이 없어야 한다.
//
// live가 0이면 빈 순번이다. 보내는 쪽이 순번을 준 뒤에 보낼 수 없게 된 것이고, 받는 쪽은 받은
// 것으로 치고 넘어간다.
namespace rocks::net {

// 신뢰 RPC 하나의 NetPacketItem::kind다. NetRecordKind·NetTokenItemKind와 겹치지 않는다.
inline constexpr uint32 NetRpcItemKind = 5;

// 패킷이 나른 신뢰 RPC 하나를 가리킨다. 순번 위에 흐름의 회차를 둔다.
inline NetPacketItem NetRpcItemOf(NetObjectId object, uint16 sequence, uint8 epoch) noexcept {
    static_assert(NetObjectId::IndexBits <= NetPacketItem::IdBits);
    return NetPacketItem{.kind = NetRpcItemKind,
                         .id = object.Index(),
                         .first = uint32{sequence} | uint32{epoch} << 16,
                         .second = object.Generation()};
}

inline constexpr uint32 NetRpcSequenceBits = 6;
// 앞의 것이 확정되지 않은 채 보내는 수다. 순번의 폭이 앞뒤 32개를 꼭 채운다.
inline constexpr uint32 NetRpcWindow = 32;
inline constexpr uint32 NetRpcLengthBits = 14;
inline constexpr uint32 NetRpcHeaderBits = 4 + 5;
// 부른 때 하나의 상한이다.
inline constexpr uint32 NetRpcTimeBits = 1 + 32 + 8 + 1 + 12 + 8;
// 인자와 부른 때를 뺀 항목 하나의 상한이다. 앞의 1 bit까지 센다.
inline constexpr uint32 NetRpcMaxItemBits =
    1 + NetObjectId::IndexBits + 8 + 8 + 1 + NetRpcSequenceBits + 1 + 17 + 8 + NetRpcLengthBits;
// 한 패킷에 언제나 들어가는 인자의 상한이다. 끝의 1 bit를 뺐다.
inline constexpr uint32 NetRpcMaxArgumentBits =
    static_cast<uint32>(NetGuaranteedContentBytes * NetBitsPerByte) - NetRpcHeaderBits -
    NetRpcMaxItemBits - NetRpcTimeBits - 1;
static_assert(NetRpcMaxArgumentBits < uint32{1} << NetRpcLengthBits);

// 레코드에 붙는 RPC의 인자의 상한이다. 뺀 것은 내용이 없는 갱신 레코드 하나와 인자를 뺀 항목
// 하나(50 bit)다: State 머리, 레코드의 종류·번호·표식, 부분과 필드의 빈 mask, 합이 없는 tail, 끝의
// 1 bit, byte 맞춤.
inline constexpr uint32 NetStateRpcOverheadBits = 256;
inline constexpr uint32 NetStateRpcMaxArgumentBits =
    static_cast<uint32>(NetGuaranteedContentBytes * NetBitsPerByte) - NetStateRpcOverheadBits;
static_assert(NetStateRpcMaxArgumentBits < uint32{1} << NetRpcLengthBits);

// 파괴 레코드 하나에 붙는 RPC의 bit 수다. 항목의 머리도 센다. 파괴 레코드는 내용이 없는 갱신
// 레코드보다 짧으므로 이만큼이면 빈 패킷에 언제나 들어간다.
inline constexpr uint32 NetRecordRpcMaxItemBits = 50;
inline constexpr uint32 NetDestroyRpcBits = NetStateRpcMaxArgumentBits + NetRecordRpcMaxItemBits;

inline constexpr uint32 NetRpcLargeLengthBits = 20;
inline constexpr uint32 NetRpcMaxLargeBits = NetRpcMaxLargeBytes * NetBitsPerByte;
static_assert(NetRpcMaxLargeBits < uint32{1} << NetRpcLargeLengthBits);
// 메시지에서 인자를 뺀 것의 상한이다. byte 맞춤도 센다.
inline constexpr usize NetRpcMessageOverheadBytes = 32;

struct NetRpcItem {
    // 레코드에 붙는 것이면 비어 있다.
    NetObjectId object{};
    uint8 stream = 0;
    bool reliable = false;
    bool live = true;
    // 메시지로 간다. 언제나 reliable이고 live다.
    bool large = false;
    // 하위 NetRpcSequenceBits만 싣는다. large면 모두 싣는다. reliable일 때만 뜻이 있다.
    uint16 sequence = 0;
    // 아래는 live일 때만 뜻이 있다.
    uint32 part = 0; // NetObjectReference::part
    uint8 number = 0;
    uint32 length = 0;
    // 클라이언트가 보낸 것만 갖는다. 진행률은 QuantizeRpcTime의 것이다.
    RpcTime time{};
};

// 빈도와 상한을 셀 때의 크기다. 두 쪽이 같은 값을 내야 한다. 머리는 폭과 무관하게 한 값으로 세고,
// 엔진이 붙이는 부른 때는 세지 않는다.
constexpr uint32 NetRpcCost(uint32 argumentBits) noexcept {
    return (NetRpcMaxItemBits + argumentBits + NetBitsPerByte - 1) / NetBitsPerByte;
}

ROCKS_NETREPLICATION_API void WriteRpcHeader(NetBitWriter& writer, uint8 worldEpoch,
                                             uint32 indexBits) noexcept;

struct NetRpcHeader {
    uint8 worldEpoch = 0;
    uint32 indexBits = 0;
};

// 틀린 값이면 reader가 실패한다. 아래도 같다.
ROCKS_NETREPLICATION_API NetRpcHeader ReadRpcHeader(NetBitReader& reader) noexcept;

// wire가 나르는 값이다. 부른 때보다 앞선 것을 보고 있으면 부른 때로 자르고,
// 너무 오래된 것이면 본 때를 모르는 것으로 한다.
ROCKS_NETREPLICATION_API RpcTime QuantizeRpcTime(const RpcTime& time) noexcept;

// 앞의 1 bit부터 인자 바로 앞까지 쓴다. previous는 이 frame에서 시각을 실은 앞 항목의 것이고 없으면
// null이다.
ROCKS_NETREPLICATION_API void WriteRpcItem(NetBitWriter& writer, const NetRpcItem& item,
                                           uint32 indexBits,
                                           const RpcTime* previous = nullptr) noexcept;
// 앞의 1 bit는 이미 읽었다. 인자 바로 앞까지 읽는다. 인자가 남은 bit보다 길면 틀린 것이다.
ROCKS_NETREPLICATION_API NetRpcItem ReadRpcItem(NetBitReader& reader, uint32 indexBits,
                                                uint32 maxObjects,
                                                const RpcTime* previous = nullptr) noexcept;

// 미리 직렬화한 인자의 앞 length bit를 쓴다.
ROCKS_NETREPLICATION_API void WriteRpcBits(NetBitWriter& writer, Span<const uint8> bits,
                                           uint32 length) noexcept;

// 레코드에 붙는 것을 앞의 1 bit부터 인자 바로 앞까지 쓴다. object와 stream은 보지 않는다.
ROCKS_NETREPLICATION_API void WriteRecordRpc(NetBitWriter& writer, const NetRpcItem& item) noexcept;
// 앞의 1 bit는 이미 읽었다. 나머지는 ReadRpcItem과 같다.
ROCKS_NETREPLICATION_API NetRpcItem ReadRecordRpc(NetBitReader& reader) noexcept;

// 메시지를 종류부터 인자 바로 앞까지 쓴다. serverTick은 서버만 준다. null이면
// item의 부른 때를 싣는다.
ROCKS_NETREPLICATION_API void WriteRpcMessage(NetBitWriter& writer, const NetRpcHeader& header,
                                              const uint32* serverTick,
                                              const NetRpcItem& item) noexcept;
// ReadRpcHeader 뒤부터 인자 바로 앞까지 읽는다. serverTick이 null이면 클라이언트가 보낸 것이다.
// 인자 뒤에 byte 맞춤 말고 남는 것이 있어도 틀린 것이다.
ROCKS_NETREPLICATION_API NetRpcItem ReadRpcMessage(NetBitReader& reader, uint32 indexBits,
                                                   uint32 maxObjects, uint32* serverTick) noexcept;

// 받은 하위 bit가 다음에 기다리는 순번 expected에서 얼마나 떨어졌는지다. 음수면 이미 받은 것이다.
constexpr int32 NetRpcSequenceOffset(uint16 expected, uint16 received) noexcept {
    constexpr uint32 Mask = (uint32{1} << NetRpcSequenceBits) - 1;
    const auto ahead = static_cast<int32>((uint32{received} - uint32{expected}) & Mask);
    return ahead < static_cast<int32>(NetRpcWindow) ? ahead : ahead - static_cast<int32>(Mask) - 1;
}

} // namespace rocks::net

#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetBitWriter.h>
#include <NetReplication/NetInputSchema.h>

namespace rocks::net {

// 한 연결이 조종하는 묶음의 구성원 수다.
inline constexpr uint32 NetMaxInputMembers = 16;
// 묶음의 입력이 가장 클 때의 bit 수다. 한 tick의 입력이 늘 패킷 하나에 든다.
inline constexpr uint32 NetMaxInputTickBits = 4'096;

// 구성원 하나의 입력이다. 내용은 NetInputPieces가 갖는다.
struct NetInputPiece {
    uint8 slot = 0;
    uint16 bitLength = 0;
    uint16 offset = 0;
};

// 한 tick의 입력이다: 구성원마다 조각 하나(Docs/Design/GameNetworking 9.17·9.20절). 쓸 때까지
// wire의 bit 그대로 쥔다. 그래서 어느 구성원의 것인지 아직 몰라도 받아 둘 수 있다.
//
//   pieces := pieceCount(5) (slot(8) bitLength(10) body)*
//
// 사용 예:
//   pieces.TryAdd(slot, schema, state, context);   // 보내는 쪽, 구성원마다
//   pieces.Write(writer);
//   if (NetInputPieces::Skip(reader)) { ... }      // 받는 쪽: 틀린 것이 없는지 먼저 본다
//   pieces.TryRead(copyOfReader);
class ROCKS_NETPREDICTION_API NetInputPieces {
public:
    NetInputPieces() noexcept;

    // 메모리는 다음에 쓰게 쥐고 있는다.
    void Clear() noexcept;

    // 오류: OutOfMemory(그때 이 조각은 들지 않는다).
    Result<void> TryAdd(uint8 slot, const NetInputSchema& schema, Span<const uint8> state,
                        const NetValueContext& context) noexcept;
    void Write(NetBitWriter& writer) const noexcept;
    // Write가 쓰는 bit 수다.
    usize BitCount() const noexcept;

    // 조각들을 읽지 않고 지나간다. 문법이 틀렸으면 거짓이다: 너무 많거나, 모자라거나, 자리가 같은
    // 것이 둘이다.
    static bool Skip(NetBitReader& reader) noexcept;
    // 앞의 것을 버리고 읽는다. 실패하면 비어 있다. 오류: 문법이 틀렸으면 CorruptData, OutOfMemory.
    Result<void> TryRead(NetBitReader& reader) noexcept;

    Span<const NetInputPiece> View() const noexcept {
        return pieces_.View();
    }

    // 그 자리의 조각을 state에 읽는다. 없으면 NotFound, 길이가 타입과 맞지 않거나 값이 틀렸으면
    // CorruptData다. 실패하면 state의 일부만 바뀌어 있을 수 있다.
    Result<void> ReadState(uint8 slot, const NetInputSchema& schema, Span<uint8> state,
                           const NetValueContext& context) const noexcept;

private:
    Array<NetInputPiece> pieces_;
    Array<uint8> bytes_;
};

} // namespace rocks::net

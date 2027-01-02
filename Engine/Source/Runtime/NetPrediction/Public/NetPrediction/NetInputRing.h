#pragma once

#include <NetBase/NetTick.h>
#include <NetPrediction/NetInputPieces.h>

namespace rocks::net {

// 최근 tick들의 입력이다. TickCount보다 낡은 것은 새 것이 덮는다. 서버는 아직 돌리지 않은 입력을,
// 클라이언트는 이미 돌린 입력을 쥔다(다시 보내거나 다시 돌릴 때 쓴다).
//
// 사용 예:
//   NetInputRing<16> queue;
//   queue.Begin(tick).TryRead(reader);
//   if (const NetInputPieces* pieces = queue.Find(tick)) { ... }
template <uint32 TickCount>
class NetInputRing {
public:
    // 빈 것을 돌려준다. 그 칸에 있던 것은 버린다.
    NetInputPieces& Begin(NetTick tick) noexcept {
        Cell& cell = cells_[tick.value % TickCount];
        cell.tick = tick;
        cell.pieces.Clear();
        return cell.pieces;
    }

    // 없으면 null이다.
    const NetInputPieces* Find(NetTick tick) const noexcept {
        const Cell& cell = cells_[tick.value % TickCount];
        return tick.IsValid() && cell.tick == tick ? &cell.pieces : nullptr;
    }

private:
    struct Cell {
        NetTick tick;
        NetInputPieces pieces;
    };

    Cell cells_[TickCount];
};

// 클라이언트가 돌린 입력이다.
inline constexpr uint32 NetInputHistoryTicks = 128;
using NetInputHistory = NetInputRing<NetInputHistoryTicks>;

} // namespace rocks::net

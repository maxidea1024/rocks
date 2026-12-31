#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class TransactionHistory;

// Transaction 닫기 직전 구독자다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 1 — UE
// ETransactionStateEventType::PreTransactionFinalized). End가 깊이 1인 열린 Transaction을 닫을 때,
// 깊이를 줄이고 확정하기 전에 차례(TransactionClosingOrder)와 등록 순으로 불린다. 부르는 동안
// Transaction은 열려 있어(같은 id) 그 안의 값 편집(EditObjects·EditField)과 구조 기록(기록
// 진입점·RecordStructural)이 그 Transaction에 들고, 같은 undo로 함께 되돌아간다. 그 안의 Begin은
// 중첩이고 그 End는 이 통지를 다시 부르지 않는다. 통지 안에서 연 중첩 Transaction·Interactive
// 편집·준비 구간·배타 상호작용을 닫지 않고 돌아오면 Fatal이다. 같은 Transaction을 닫는 End(깊이
// 1)·Cancel은 Busy다. Cancel, 이미 취소된 Transaction을 닫는 End, 깊이 2 이상의 End는 부르지
// 않는다. 소유 스레드에서 불린다.
//
// 사용 예(남이 연 Transaction에서 예약된 병합을 닫기 전에 쓴다):
//   class MergeFlush final : public TransactionClosingListener {
//   public:
//       void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept override {
//           FlushPendingMerges();   // EditObjects로 쓴다 — 닫히는 Transaction에 기록된다
//       }
//   };
//   (void)history.AddClosingListener(flush);   // 끝낼 때 history.RemoveClosingListener(flush)
//
// 수명: TransactionHistory::RemoveClosingListener까지 산다.
class TransactionClosingListener {
public:
    virtual void OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept = 0;

protected:
    ~TransactionClosingListener() = default;
};

} // namespace rocks::editor

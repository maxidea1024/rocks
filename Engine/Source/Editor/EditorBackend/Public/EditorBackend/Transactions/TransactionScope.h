#pragma once

#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks::editor {

// 한 함수 안의 Transaction 범위다(UE FScopedTransaction —
// Docs/Design/RocksStrata/15-Transactions.ko.md 15.3절 4). 생성자가 Begin, 소멸자가 End(그 id)다.
// Cancel() 뒤 소멸자는 End를 부르지 않는다. Begin이 실패한 범위는 아무것도 하지 않고(IsOpen 거짓)
// 원인을 Warning으로 남긴다. 이동·복사하지 않는다.
//
// 사용 예:
//   {
//       TransactionScope scope(history, "Rename Asset");
//       auto edited = EditField(...);
//       if (!edited) { (void)scope.Cancel(); }
//   }
class ROCKS_EDITORBACKEND_API TransactionScope {
public:
    TransactionScope(TransactionHistory& history, StringView title,
                     StringView context = {}) noexcept;
    ~TransactionScope() noexcept;

    TransactionScope(const TransactionScope&) = delete;
    TransactionScope& operator=(const TransactionScope&) = delete;

    // Begin이 성공했고 아직 Cancel하지 않았다.
    bool IsOpen() const noexcept {
        return open_;
    }

    uint64 Id() const noexcept {
        return id_;
    }

    // 바깥 Transaction 전체를 취소한다(TransactionHistory::Cancel). 실패(Busy 등)면 범위는 열린
    // 채다.
    Result<TransactionOutcome> Cancel() noexcept;

    // 다른 쪽이 이 Transaction을 이미 끝냈다(Canceled 알림의 id가 Id()와 같다 — Tryout 시작이 열린
    // 끌기를 취소할 때). 소멸자가 End를 부르지 않는다. 아직 열려 있는 Transaction에 부르면
    // Fatal이다.
    void Abandon() noexcept;

private:
    TransactionHistory& history_;
    uint64 id_ = 0;
    bool open_ = false;
};

} // namespace rocks::editor

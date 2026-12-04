#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/EditObjects.h>

namespace rocks::editor {

class TransactionHistory;
struct TransactionOutcome;

// 여러 프레임에 걸친 작업(drag)이 쥐는 열린 Transaction 표지다(UE FScopedTransaction의 Index —
// Docs/Design/RocksStrata/15-Transactions.ko.md 15.3절 5). TransactionHistory::BeginToken이 만들고
// End()·Cancel()이 닫는다. 끝내지 않고 소멸하면 End하고 Warning을 남긴다(drag가 놓쳐도 기록이
// 남게). 이동만 된다. 규칙: InteractiveEdit::Begin은 토큰을 연 뒤에 부른다(Update는 기록을 만들지
// 않는다).
//
// 사용 예(슬라이더 drag):
//   auto token = history.BeginToken("Drag Level");
//   auto edit = InteractiveEdit::Begin(registry, access, request);
//   ...                                         // 프레임마다 edit.Update
//   (void)edit.Value().Commit(&Write, &state);
//   (void)token.Value().End();
class ROCKS_EDITORBACKEND_API TransactionToken {
public:
    TransactionToken() noexcept = default;
    TransactionToken(TransactionToken&& other) noexcept;
    TransactionToken& operator=(TransactionToken&& other) noexcept;
    TransactionToken(const TransactionToken&) = delete;
    TransactionToken& operator=(const TransactionToken&) = delete;
    ~TransactionToken() noexcept;

    bool IsOpen() const noexcept {
        return history_ != nullptr;
    }

    uint64 Id() const noexcept {
        return id_;
    }

    // 닫는다(TransactionHistory::End). 닫힌 토큰이면 InvalidArgument.
    Result<void> End() noexcept;

    // 취소한다(TransactionHistory::Cancel — 실패면 열린 채다). 닫힌 토큰이면 InvalidArgument.
    Result<TransactionOutcome> Cancel() noexcept;

private:
    friend class TransactionHistory;

    TransactionToken(TransactionHistory& history, uint64 id) noexcept
        : history_(&history), id_(id) {
    }

    // 열린 토큰을 닫는다(소멸·이동 대입 — 끝내지 않은 drag 경고와 End).
    void Close() noexcept;

    TransactionHistory* history_ = nullptr;
    uint64 id_ = 0;
};

} // namespace rocks::editor

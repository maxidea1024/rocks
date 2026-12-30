#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Platform/Fatal.h>

// 기록부의 Spawn 준비 구간이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.15절 3 — 지연
// Spawn과 FinishSpawning 사이에 prepare가 기록 진입점·명령·값 편집 기록을 쓰지 않게 막는다).
namespace rocks::editor {

Result<void> TransactionHistory::BeginSpawnPrepare() noexcept {
    if (preparing_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    preparing_ = true;
    prepareViolated_ = false;
    return Result<void>::Success();
}

Result<void> TransactionHistory::EndSpawnPrepare() noexcept {
    if (!preparing_) {
        platform::Fatal("A transaction history spawn prepare section was closed but never opened");
    }

    preparing_ = false;
    const bool violated = prepareViolated_;
    prepareViolated_ = false;
    // 미룬 비우기는 여기서 하지 않는다(FinishSpawning 전에 HistoryChanged를 받은 쪽이 Transaction을
    // 열지 않게 — 진입점이 끝날 때 ResetIfRequested로 한다, 40.15절 3).
    return violated ? Result<void>::Failure(ErrorCode::Busy) : Result<void>::Success();
}

} // namespace rocks::editor

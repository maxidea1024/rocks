#pragma once

namespace rocks::editor {

// 사용자 파일 하나의 "처음 실패만 알림" 상태다(Docs/Design/RocksStrata 27장 STD95). 단축키를 바꿀
// 때마다 쓰는 파일이 연달아 실패해도 알림이 쌓이지 않게, 알린 뒤 성공 전까지 막는다.
//
// 사용 예:
//   if (!saved && notice.OnFailure()) { /* 알림을 낸다 */ }
//   if (saved) { notice.OnSuccess(); }
class UserFileFailureNotice {
public:
    // 실패를 받는다. 막혀 있지 않았으면(처음) 참 — 부르는 쪽이 알린다 — 이고 막는다.
    bool OnFailure() noexcept {
        if (blocked_) {
            return false;
        }

        blocked_ = true;
        return true;
    }

    // 성공을 받아 막음을 푼다(다음 실패를 다시 알린다).
    void OnSuccess() noexcept {
        blocked_ = false;
    }

    bool IsBlocked() const noexcept {
        return blocked_;
    }

private:
    bool blocked_ = false;
};

} // namespace rocks::editor

#pragma once

#include "BakeEditState.h"

namespace rocks::bake_session {

// 굽는 동안 고친 것을 언제 다시 읽을지 정한다(Docs/Design/Ignis 14.20.9절 IG-V6b "알림"). 잇달아
// 고치는 동안은 기다리고, 잠깐의 실패로 읽지 못했으면 간격을 늘려 가며 다시 하게 한다. 시각은 모두
// 부르는 쪽이 준다(platform::MonotonicNanoseconds).
//
// 예:
//   edits.Note(now);                                 // 물체를 옮겼다
//   if (edits.State(now) == BakeEditState::Due) {
//       edits.Take();
//       ... 장면을 다시 읽는다. 잠깐의 실패면 edits.Retry(now);
//   }
class ROCKS_IGNIS_API BakeEdits {
public:
    // 읽지 못한 것을 다시 하기까지의 처음 간격과 가장 긴 간격이다.
    static constexpr uint64 FirstRetryNanoseconds = 500'000'000;
    static constexpr uint64 LongestRetryNanoseconds = 30'000'000'000;

    // 마지막으로 고친 뒤 delayNanoseconds 동안 조용하면 읽는다.
    void SetDelay(uint64 delayNanoseconds) noexcept {
        delay_ = delayNanoseconds;
    }

    void Note(uint64 now) noexcept;

    // 끌기처럼 끝나지 않은 편집이 있는지다. 있는 동안은 읽지 않고, 끝나면 고친 것으로 센다.
    void SetEditing(bool isEditing, uint64 now) noexcept;

    bool IsEditing() const noexcept {
        return isEditing_;
    }

    // 고친 것이 있는 것으로 하고 기다리지 않는다.
    void MakeDue() noexcept;

    // 이제 읽는다. 뒤에 고친 것만 다시 센다.
    void Take() noexcept;

    // 잠깐의 실패로 읽지 못했다. 고치지 않아도 조금 뒤에 다시 읽는다.
    void Retry(uint64 now) noexcept;

    // 끝까지 읽었다. 다음 실패는 처음 간격부터 다시 한다.
    void NoteRead() noexcept;

    BakeEditState State(uint64 now) const noexcept;

private:
    uint64 delay_ = 0;
    uint64 dueAt_ = 0;
    uint64 retryAt_ = 0;
    uint64 retryDelay_ = FirstRetryNanoseconds;
    bool hasEdit_ = false;
    bool hasRetry_ = false;
    bool isEditing_ = false;
};

} // namespace rocks::bake_session

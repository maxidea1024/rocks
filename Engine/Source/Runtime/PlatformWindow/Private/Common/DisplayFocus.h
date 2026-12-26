#pragma once

#include <Base/Types.h>

// 모니터의 해상도를 바꾼 창이 앱을 떠났는지 판정한다(Docs/Design/UiToolkit 19.2절 "창 모드").
// 해상도를 바꾸는 순간 OS는 앱의 활성을 잠깐 거두었다가 돌려주기도 한다. 그 신호를 바로 믿고 창을
// 내리면 해상도를 고를 때마다 앱이 최소화된다. 그래서 신호는 적어 두기만 하고, 펌프 끝에서 지금
// 앞에 있는 창을 보고 정한다. 플랫폼 헤더 없이 값만 다뤄 EngineTests로 시험한다. 창 소유
// 스레드에서만 쓴다.
//
// 사용 예(창 backend):
//   focus.NoteChanged(now);                  // 이 창이 해상도를 바꾼 뒤
//   focus.NoteLeft();                        // 앱이 비활성이 됐다
//   switch (focus.Settle(front, now)) { ... } // 메시지를 모두 처리한 뒤
namespace rocks::platform {

// 시험(DisplayFocusTests)이 부르므로 export한다(Modular 링크).
class ROCKS_PLATFORMWINDOW_API DisplayFocus {
public:
    // 지금 앞에 있는 창이다. Nobody는 OS가 앞 창을 바꾸는 중이거나 화면이 잠긴 때다.
    enum class Front : uint8 {
        Ours,
        Nobody,
        Other
    };

    // None이면 할 일이 없다. Reclaim이면 창을 다시 앞으로 가져온다. Leave면 해상도를 돌려주고 창을
    // 내린다.
    enum class Action : uint8 {
        None,
        Reclaim,
        Leave
    };

    // 해상도를 바꾼 뒤 이 시간 안에 앞 창을 잃으면 그 변경 때문으로 본다. 모니터가 새 신호를 잡는
    // 데 걸리는 시간이다.
    static constexpr uint64 ChangeNanoseconds = 3'000'000'000;

    // 이 창이 모니터의 해상도를 바꿨다. 되찾기를 한 번 허락한다.
    void NoteChanged(uint64 now) noexcept;

    // 앱이 비활성이 됐다는 신호가 왔다.
    void NoteLeft() noexcept;

    // 메시지를 모두 처리한 뒤의 판정이다. 앱이 앞에 있으면 신호를 잊는다. 해상도를 바꾼 직후에
    // 잃었으면 한 번만 되찾고, 그래도 다른 앱이 앞에 있으면 떠난 것이다.
    Action Settle(Front front, uint64 now) noexcept;

private:
    uint64 changedAt_ = 0;
    bool left_ = false;
    bool mayReclaim_ = false;
};

} // namespace rocks::platform

#pragma once

#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks::ui {

// 창 호스트가 주는 커서 서비스다(Docs/Design/UiToolkit 23.5절 — UE
// FReply::UseHighPrecisionMouseMovement· SetMousePos). Application이 잠근
// capture(PointerReply::lockCursor)에 LockPointer, capture가 풀릴 때 UnlockPointer를 부른다. 좌표는
// UI 창 좌표다. 구현은 창 호스트가 platform::Window LockPointer·UnlockPointer·SetCursorPosition으로
// 한다(UiCore는 PlatformWindow에 의존하지 않는다).
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(창 호스트):
//   class HostCursor final : public CursorService {
//       Result<void> LockPointer(Vec2 at) noexcept override { return window.LockPointer(at.x,
//       at.y); } void UnlockPointer(Vec2 at) noexcept override {
//           window.UnlockPointer();
//           (void)window.SetCursorPosition(at.x, at.y);
//       }
//   };
//   (void)app.SetCursorService(cursor);
class CursorService {
public:
    virtual ~CursorService() noexcept = default;

    // 커서를 숨기고 at에 붙여 둔다. 그 뒤 Move는 이동량(relative)을 싣는다. 실패하면(Unsupported
    // 등) Application은 경고를 남기고 capture만 한다.
    virtual Result<void> LockPointer(Vec2 at) noexcept = 0;
    // 잠금을 풀고 커서를 보이며 releaseAt으로 옮긴다.
    virtual void UnlockPointer(Vec2 releaseAt) noexcept = 0;

    // 아래 셋은 창 안에 놓인 게임 viewport가 쓴다(Docs/Design/UiToolkit 51.5절 "창 안 viewport").
    // 구현하지 않은 창 호스트는 Unsupported다.

    // 이 창 위의 커서를 보이거나 숨긴다. 숨긴 쪽이 다시 보인다. 커서가 자기 자리를 떠날 때도
    // 보인다.
    virtual Result<void> SetCursorVisible(bool) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 커서를 area(창 좌표, 반열린 [min, max)) 안에 가둔다. 값이 없으면 푼다.
    //
    // 사용 예:
    //   (void)cursor->ConfinePointer(IntRect({left, top}, {right, bottom}));
    //   (void)cursor->ConfinePointer({});
    virtual Result<void> ConfinePointer(const Optional<IntRect>&) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 커서를 at으로 옮긴다. 창에 초점이 없으면 옮기지 않고 성공이다.
    virtual Result<void> MovePointer(Vec2) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 이 창이 활성 창인지다. 게임 화면은 뒤에 있는 창에서 마우스와 초점을 가져가지 않는다(UE
    // FSlateApplication::IsActive). 창을 모르는 구현은 참이다.
    virtual bool IsWindowActive() const noexcept {
        return true;
    }
};

} // namespace rocks::ui

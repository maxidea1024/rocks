#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <InputActions/InputKey.h>

namespace rocks::ui {

// 화면 동작 action의 지금 키를 내주는 원천이다(UE 라우터가 Enhanced Input에 묻는
// QueryKeysMappedToAction — Docs/Design/UiToolkit 51.6절 "UG2c 세부"). ScreenInputRouter가 처리하지
// 않은 누름을 화면 동작에 맞출 때 mapping마다 부른다. 게임에서는 UiWorld PlayerScreenUi가 그
// PC 평가기의 바인딩으로, Gameplay가 없는 호스트는 PlayerActionInputKeys가 구현한다.
//
// 사용 예:
//   PlayerActionInputKeys keys(actionInput);
//   router.SetActionKeys(&keys);
class ROCKS_UISCREENS_API ScreenActionKeys {
public:
    virtual ~ScreenActionKeys() noexcept = default;
    // action의 지금 키를 keys 끝에 붙인다(keys는 비우지 않는다 — 부르는 쪽이 비운다). 키가 없으면
    // 아무것도 붙이지 않고 성공이다. 오류: 붙이기 할당 실패 OutOfMemory(앞서 붙인 키는 남는다).
    virtual Result<void> KeysFor(const Guid& action,
                                 Array<input::InputKey>& keys) const noexcept = 0;
};

} // namespace rocks::ui

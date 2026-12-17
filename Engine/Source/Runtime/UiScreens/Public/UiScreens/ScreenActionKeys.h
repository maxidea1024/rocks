#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <InputActions/InputKey.h>
#include <UiScreens/ScreenActionInfo.h>

namespace rocks::ui {

// 화면 동작 action의 지금 키와 표시 자료를 내주는 원천이다(UE 라우터가 Enhanced Input에 묻는
// QueryKeysMappedToAction — Docs/Design/UiToolkit 51.6절 "UG2c 세부", 51.7절 UG3b 3항).
// KeysFor는 ScreenInputRouter가 처리하지 않은 누름을 화면 동작에 맞출 때 mapping마다 부르고,
// InfoFor는 동작 아이콘·표시줄 위젯이 부른다(UG3b3부터는 라우터도 generic 판정에 부른다).
// 게임에서는 UiWorld PlayerScreenInfo가 그 PC 평가기 표의 snapshot으로, Gameplay가 없는 호스트는
// PlayerActionInputKeys가 구현한다.
//
// 사용 예:
//   PlayerActionInputKeys keys(actionInput);
//   router.SetActionKeys(&keys);
//   ScreenActionInfo info(allocator);
//   if (auto known = keys.InfoFor(jump, info); known && known.Value()) { /* info.keys[0] */ }
class ROCKS_UISCREENS_API ScreenActionKeys {
public:
    virtual ~ScreenActionKeys() noexcept = default;
    // action의 지금 키를 keys 끝에 붙인다(keys는 비우지 않는다 — 부르는 쪽이 비운다). 키가 없으면
    // 아무것도 붙이지 않고 성공이다. 오류: 붙이기 할당 실패 OutOfMemory(앞서 붙인 키는 남는다).
    virtual Result<void> KeysFor(const Guid& action,
                                 Array<input::InputKey>& keys) const noexcept = 0;
    // 평가기 표에 있는 action(바인딩된 것·주입 전용 것 모두)의 표시 자료를 out에 쓰고 참이다. 표에
    // 없으면 거짓이고 out은 그대로다. 오류: 할당 실패 OutOfMemory(out은 그대로다).
    virtual Result<bool> InfoFor(const Guid& action, ScreenActionInfo& out) const noexcept = 0;
    // action이 generic(화면 바인딩 콜백으로 처리 —
    // ScreenActionMetadata::isGenericInputAction)인지다. 평가기 표에 없으면 참이다(metadata
    // 기본값). 라우터가 누를 때마다 부르므로 할당하지 않는다 (Docs/Design/UiToolkit 51.7절 "UG3b3
    // 구현 세부" 1항).
    virtual bool IsGenericAction(const Guid& action) const noexcept = 0;
};

} // namespace rocks::ui

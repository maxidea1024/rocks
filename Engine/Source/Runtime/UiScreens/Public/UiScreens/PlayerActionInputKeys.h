#pragma once

#include <InputActions/PlayerActionInput.h>
#include <UiScreens/ScreenActionKeys.h>

namespace rocks::ui {

// PlayerActionInput 하나의 지금 바인딩으로 화면 동작 키를 내준다(Gameplay가 없는 호스트 — UiDemo
// 갤러리·시험, Docs/Design/UiToolkit 51.6절 "UG2c 세부"). 바인딩은 평가기의 마지막 다시 만들기
// 결과이므로 리바인딩·context 우선순위를 따르고, 바뀐 것은 다음 평가(ApplyPendingChanges) 뒤부터다.
// input은 이 객체보다 오래 살아야 한다.
//
// 사용 예:
//   input::PlayerActionInput actions(allocator);
//   (void)actions.AddContext(Move(bundle), 0);
//   (void)actions.ApplyPendingChanges(state, 0, nullptr);
//   PlayerActionInputKeys keys(actions);
//   router.SetActionKeys(&keys);
class ROCKS_UISCREENS_API PlayerActionInputKeys final : public ScreenActionKeys {
public:
    explicit PlayerActionInputKeys(const input::PlayerActionInput& input) noexcept;
    // 그 action에 묶인 바인딩의 키다(같은 키는 한 번). 오류는 ScreenActionKeys::KeysFor와 같다.
    Result<void> KeysFor(const Guid& action, Array<input::InputKey>& keys) const noexcept override;
    // 평가기 표의 액션 설정(description·metadata)과 지금 키다. 오류는 ScreenActionKeys::InfoFor와
    // 같다.
    Result<bool> InfoFor(const Guid& action, ScreenActionInfo& out) const noexcept override;
    // 평가기 표의 액션 설정 metadata다(표에 없으면 참).
    bool IsGenericAction(const Guid& action) const noexcept override;

private:
    const input::PlayerActionInput& input_;
};

} // namespace rocks::ui

#pragma once

#include <Base/Guid.h>
#include <UiScreens/ScreenInputConfig.h>

namespace rocks::ui {

// 활성 화면의 입력 설정을 게임 쪽에 적용하는 호스트다(UE CommonUI ApplyUIInputConfig가 부르는
// PlayerController·GameViewportClient — Docs/Design/UiToolkit 21.3·51.6절). UiWorld
// PlayerScreenUi가 구현하고, UiScreens는 Gameplay에 의존하지 않는다. ScreenInputRouter가 설정이
// 바뀔 때만 부른다. 라우터를 바꾸면 새 라우터가 처음부터 다시 적용하므로, 구현은 같은 값이 다시
// 와도 한 번 적용한 것처럼 다뤄야 한다(원하는 값을 든다 — 51.6절 UG2a 2항).
//
// 사용 예:
//   class PlayerScreenInput final : public ScreenInputHost { ... };
//   router.SetInputHost(&playerInput);
class ROCKS_UISCREENS_API ScreenInputHost {
public:
    virtual ~ScreenInputHost() noexcept = default;
    // 이동·시선 입력 무시다(UE SetIgnoreMoveInput·SetIgnoreLookInput). 한 라우터는 앞서 true를 부른
    // 적이 없으면 false를 부르지 않는다.
    virtual void SetIgnoreMoveInput(bool ignore) noexcept = 0;
    virtual void SetIgnoreLookInput(bool ignore) noexcept = 0;
    // viewport 쪽 설정(capture 모드·잠금 모드·capture 중 커서 숨김)과 PC 커서 표시를 적용한다(UE
    // ApplyUIInputConfig 1907–1985행): 영구 capture면 PC 커서 = 숨김의 반대·viewport focus·바로
    // capture, 아니면 PC 커서 켬·capture 해제. 다시 보이게 되면 커서를 가운데로 옮긴다.
    // touchDevice는 라우터가 본 지금 장치가 터치인지다(터치면 옮기지 않는다 — UE 1967–1971행).
    virtual void ApplyViewportInput(const ScreenInputConfig& config, bool touchDevice) noexcept = 0;
    // 눌린 채 남은 게임 입력을 푼다(UE FlushPressedKeys — Menu로 바뀔 때 한 번). 구현은 한 프레임
    // 늦춰도 된다(UE SetTimerForNextTick).
    virtual void FlushPressedKeys() noexcept = 0;
    // generic이 아닌 화면 동작(ScreenActionMetadata::isGenericInputAction 거짓)을 게임 입력
    // 액션으로 주입한다(UE UCommonUIActionRouterBase가 Enhanced Input에 넣는
    // FInputActionValue(true) — Docs/Design/UiToolkit 51.7절 UG3b 7항, "UG3b3 구현 세부"). 받으면
    // 참이고 라우터는 화면 콜백을 부르지 않는다. 거짓이면 라우터가 Warning을 한 번 남기고 바인딩
    // 콜백으로 처리한다. 기본 구현은 거짓이다(평가기가 없는 호스트 — UiDemo). 라우팅 중에 불리므로
    // 구현은 쌓기만 하고 평가기에는 나중에(PC 빌림 안에서) 넣는다.
    virtual bool InjectScreenAction(Guid action) noexcept {
        (void)action;
        return false;
    }
};

} // namespace rocks::ui

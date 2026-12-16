#pragma once

namespace rocks {

// 게임만 입력을 받는 모드다(UE FInputModeGameOnly, Docs/Design/UiToolkit 51.5절). 그 플레이어의 UI
// focus를 비우고(viewport focus), 영구 capture·상대 이동·capture 때 잠금을 바로 건다.
struct InputModeGameOnly {
    // 참이면 capture가 풀린 뒤(창 focus 상실 등) 누름으로 capture를 다시 걸 때 그 누름을 게임에
    // 주지 않는다(UE bConsumeCaptureMouseDown — CapturePermanently). focus를 되찾을 때 바로
    // capture하면(GameViewportUi::SetWindowFocused의 captureAllowed) 소비할 누름이 없다.
    bool consumeCaptureMouseDown = true;
};

} // namespace rocks

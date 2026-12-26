#pragma once

#include "ScreenHost.h"

#include <Base/Types.h>

namespace sandbox {

// 지형이 화면에 다 그려질 때까지 기다린다. 셰이더 공급이 가라앉아도 렌더러는 머티리얼의 텍스처나
// pass를 더 기다릴 수 있고, 그동안 그 지형이나 편집 표시는 화면에서 빠진다. 프레임 수로 짐작하지
// 않고, 렌더러가 기다리는 것 없이 그렸다고 알린 프레임을 본다.
//
// 사용 예:
//   if (!supply_.IsSettled() || !wait_.IsReady(frame.screen)) { return false; }
//   frame.screen.SetCaptureSlot(slot);   // 이 프레임을 남긴다
//   ...
//   wait_.Restart();                     // 장면을 바꾼 뒤
class TerrainPictureWait final {
public:
    // 장면이나 카메라를 바꿨으니 다시 기다린다.
    void Restart() noexcept {
        waiting_ = false;
    }

    // 처음 부른 프레임이나 그 뒤에 넘긴 프레임이 온전히 그려졌는지다. 바꾼 것이 렌더 장면에 닿을
    // 만큼 프레임이 지난 뒤에 부르기 시작한다.
    bool IsReady(const screen::ScreenHost& screen) noexcept {
        if (!waiting_) {
            waiting_ = true;
            submitted_ = screen.FramesSubmitted();
        }

        return screen.LastCompleteTerrainFrame() > submitted_;
    }

private:
    rocks::uint64 submitted_ = 0;
    bool waiting_ = false;
};

} // namespace sandbox

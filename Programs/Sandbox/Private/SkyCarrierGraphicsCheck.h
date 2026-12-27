#pragma once

#include <Base/Types.h>

namespace sandbox {

class SkyCarrierGraphics;

// 옵션 표의 자체 시험이다(`--graphics-options-check` — Docs/Design/SkyCarrierDemo.ko.md SD9). 값을
// 하나씩 고르고 몇 프레임 그린 뒤 그 값이 됐는지 본다. 끝에 모두 되돌리고 시작할 때의 값과
// 비교한다. 모르는 설정 이름과 범위 밖 값은 고르는 순간 드러난다.
//
// 사용 예:
//   SkyCarrierGraphicsCheck check(graphics);
//   if (check.Update()) { exitCode = check.Failures() != 0 ? 1 : 0; }   // 프레임마다
//
// 수명: graphics는 이 객체보다 오래 산다. 스레드: 게임 lane.
class SkyCarrierGraphicsCheck final {
public:
    explicit SkyCarrierGraphicsCheck(SkyCarrierGraphics& graphics) noexcept;

    // 프레임마다 한 번 부른다. 끝났으면 참이고, 그때 결과를 로그에 남긴다.
    bool Update() noexcept;

    bool IsFinished() const noexcept {
        return finished_;
    }

    rocks::uint32 Failures() const noexcept {
        return failures_;
    }

private:
    void Verify() noexcept;
    void Finish() noexcept;

    SkyCarrierGraphics& graphics_;
    rocks::usize option_ = 0;
    rocks::usize choice_ = 0;
    rocks::uint32 frames_ = 0;
    rocks::uint32 checked_ = 0;
    rocks::uint32 failures_ = 0;
    bool started_ = false;
    bool restoring_ = false;
    bool finished_ = false;
};

} // namespace sandbox

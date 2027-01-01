#pragma once

#include <Base/Types.h>

namespace rocks::render {

struct VirtualShadowPageStats;

// 풀이 찰 때 모든 그림자를 함께 성기게 하는 치우침의 상한이다. 2면 페이지가 많게는 16분의 1로 준다.
inline constexpr double VirtualShadowMaxPoolBias = 2.0;

// 가상 그림자의 풀이 넘치지 않게 모든 광원의 해상도를 함께 낮추는
// 값이다(Docs/Design/VirtualShadows 13.2절). GPU가 센 페이지 수를 받아 다음 프레임의 치우침을
// 정한다. 넘치면 바로 올리고, 넉넉해지면 기다렸다가 천천히 내린다. 장면마다 하나를 둔다.
//
// 사용 예(프레임마다):
//   pressure.Advance();
//   const double bias = pressure.Bias();   // 이번 프레임의 광원마다 더한다
//   ...
//   pressure.Report(stats, settings.maxPages);   // stats.poolBias는 그 프레임에 쓴 Bias()다
class ROCKS_RENDERER_API VirtualShadowPoolPressure {
public:
    // GPU가 센 수를 받는다. 몇 프레임 늦게 와도 되고, 같은 수를 여러 번 주어도 한 번만 본다. 풀의
    // 크기가 poolPages와 다르면(설정을 바꾼 직후) 버린다.
    void Report(const VirtualShadowPageStats& stats, uint32 poolPages) noexcept;

    // 프레임을 하나 넘긴다. 내릴 때가 되었으면 조금 내린다.
    void Advance() noexcept;

    // 0(온전하다) – VirtualShadowMaxPoolBias다.
    double Bias() const noexcept {
        return bias_;
    }

private:
    double bias_ = 0.0;
    // 마지막으로 받은 수가 바라는 값이다.
    double target_ = 0.0;
    uint32 lastFrame_ = 0;
    // 마지막으로 넘친 뒤, 그리고 0에 이른 뒤 지난 프레임이다.
    uint32 framesSinceFull_ = 0;
    uint32 framesAtZero_ = 0;
    // 넘친 뒤 이만큼 기다렸다가 내린다.
    uint32 wait_ = 30;
    // 넘친 뒤로 한 번이라도 내렸는가다. 그 뒤에 다시 넘치면 기다림이 는다.
    bool lowered_ = false;
};

} // namespace rocks::render

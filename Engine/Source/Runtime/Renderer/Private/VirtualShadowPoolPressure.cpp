#include <Renderer/VirtualShadowPoolPressure.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VirtualShadowPagesGpu.h>

namespace rocks::render {

namespace {

// 풀을 이만큼까지 채운다. 나머지는 카메라가 조금 움직일 때 새로 받을 페이지의 자리다.
constexpr double FullLoad = 0.85;
// 한 번에 이만큼은 올린다. 이보다 작으면 넘침이 조금씩 줄며 끝나지 않는다.
constexpr double SmallestRaise = 0.05;
// 바라는 값과의 차가 이보다 작으면 내리지 않는다. 경계에 걸친 페이지를 자꾸 새로 그리지 않는다.
constexpr double LowerMargin = 0.1;
constexpr double LowerRate = 0.1;
constexpr double ZeroBias = 0.01;
constexpr uint32 ShortestWait = 30;
constexpr uint32 LongestWait = 1920;

} // namespace

void VirtualShadowPoolPressure::Report(const VirtualShadowPageStats& stats,
                                       uint32 poolPages) noexcept {
    if (stats.poolPages == 0 || stats.poolPages != poolPages || stats.frame == lastFrame_) {
        return;
    }

    lastFrame_ = stats.frame;
    const double load =
        (static_cast<double>(stats.usedPages) + stats.failedRequests) / stats.poolPages;
    // 치우침이 1 오르면 페이지의 가로와 세로가 반이 되어 요청이 많게는 4분의 1까지 준다.
    const double used = static_cast<double>(stats.poolBias);
    const double step = load > 0.0 ? 0.5 * platform::PlatformMath::Log2(load / FullLoad)
                                   : -VirtualShadowMaxPoolBias;
    if (load <= FullLoad) {
        target_ = math::Max(used + step, 0.0);
        return;
    }

    if (lowered_) {
        wait_ = math::Min(wait_ * 2, LongestWait);
        lowered_ = false;
    }

    // 지금 값이 아니라 그 넘침을 만든 값에 더한다. 늦게 온 수가 같은 넘침을 두 번 더하지 않는다.
    target_ = math::Min(used + math::Max(step, SmallestRaise), VirtualShadowMaxPoolBias);
    bias_ = math::Max(bias_, target_);
    framesSinceFull_ = 0;
    framesAtZero_ = 0;
}

void VirtualShadowPoolPressure::Advance() noexcept {
    if (bias_ == 0.0) {
        framesAtZero_ = math::Min(framesAtZero_ + 1, LongestWait);
        if (framesAtZero_ >= wait_) {
            wait_ = ShortestWait;
            lowered_ = false;
        }

        return;
    }

    framesSinceFull_ = math::Min(framesSinceFull_ + 1, LongestWait);
    const double margin = target_ > 0.0 ? LowerMargin : 0.0;
    if (framesSinceFull_ < wait_ || bias_ - target_ <= margin) {
        return;
    }

    lowered_ = true;
    bias_ += (target_ - bias_) * LowerRate;
    if (bias_ < ZeroBias) {
        bias_ = 0.0;
        framesAtZero_ = 0;
    }
}

} // namespace rocks::render

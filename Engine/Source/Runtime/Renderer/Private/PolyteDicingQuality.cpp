#include <Renderer/PolyteDicingQuality.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// 이 몫을 넘게 쓰면 낮춘다. 넘치기 전에 낮추므로 카메라가 천천히 움직이는 동안에는 빠지는 표면이
// 없다.
constexpr float DicingHighUse = 0.9f;
// 낮출 때 맞추는 몫과, 이보다 적게 쓰면 되돌리는 몫이다.
constexpr float DicingTargetUse = 0.8f;
constexpr float DicingLowUse = 0.7f;
// 작은 삼각형의 변이 여덟 배까지 길어진다.
constexpr float DicingMinScale = 0.125f;
constexpr uint32 DicingSpareUpdates = 30;
constexpr float DicingRaise = 1.01f;
// 모두 배율의 제곱으로 줄었을 때와 견주어 이만큼도 줄지 않았으면 낮추는 것이 듣지 않는 것이다.
constexpr float DicingUsefulShare = 0.25f;

float DicingUseOf(uint32 wanted, uint32 limit) noexcept {
    return static_cast<float>(wanted) / static_cast<float>(math::Max(limit, 1u));
}

} // namespace

bool PolyteDicingQuality::IsLowest() const noexcept {
    return scale_ <= DicingMinScale;
}

void PolyteDicingQuality::Measure(float use, float usedScale) noexcept {
    if (use < DicingLowUse) {
        helps_ = true;
    }

    if (measures_ && usedScale <= scale_) {
        measures_ = false;
        const float ratio = usedScale / beforeScale_;
        const float whole = beforeUse_ * (1.0f - ratio * ratio);
        helps_ = beforeUse_ - use >= whole * DicingUsefulShare;
    }
}

bool PolyteDicingQuality::Update(const PolyteDicingDemand& demand, float usedScale) noexcept {
    // 작은 삼각형의 수는 많아야 배율의 제곱을 따른다. 길쭉한 patch와 patch의 수는 그보다 덜 줄어 몇
    // 번에 나눠 맞춰진다.
    const float use = math::Max(DicingUseOf(demand.patches, demand.maxPatches),
                                DicingUseOf(demand.microTriangles, demand.maxMicroTriangles));
    Measure(use, usedScale);
    if (use > DicingHighUse) {
        spareUpdates_ = 0;
        if (use <= 1.0f && !helps_) {
            return false;
        }

        const float fitting =
            math::Max(usedScale * math::Sqrt(DicingTargetUse / use), DicingMinScale);
        const bool lowered = fitting < scale_;
        if (lowered) {
            scale_ = fitting;
            beforeScale_ = usedScale;
            beforeUse_ = use;
            measures_ = true;
        }

        return lowered;
    }

    const float ratio = scale_ / math::Max(usedScale, DicingMinScale);
    spareUpdates_ =
        raises_ && scale_ < 1.0f && use * ratio * ratio < DicingLowUse ? spareUpdates_ + 1 : 0;
    if (spareUpdates_ >= DicingSpareUpdates) {
        scale_ = math::Min(scale_ * DicingRaise, 1.0f);
    }

    return false;
}

} // namespace rocks::render

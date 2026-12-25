#include <Renderer/PolyteStreamingQuality.h>

#include <Core/Math/MathUtility.h>

namespace rocks::render {

namespace {

// UE r.Nanite.Streaming.QualityScale.MinPoolPercentage·MaxPoolPercentage·MinQuality의 기본값이다.
constexpr float PolyteQualityLowUse = 0.7f;
constexpr float PolyteQualityHighUse = 0.85f;
constexpr float PolyteMinQuality = 0.3f;
// 한 프레임만 넘친 것(가림이 잠깐 풀림)은 보지 않고 빨리 낮춘다. 남으면 기다렸다가 천천히 되돌린다.
constexpr uint32 PolyteOverUpdates = 2;
constexpr uint32 PolyteUnderUpdates = 30;
constexpr float PolyteLowerQuality = 0.97f;
constexpr float PolyteRaiseQuality = 1.01f;

} // namespace

float PolyteStreamingQuality::Update(uint32 requestedPages, uint32 poolPages) noexcept {
    const float requested = static_cast<float>(requestedPages);
    const float pool = static_cast<float>(poolPages);
    overUpdates_ = requested > pool * PolyteQualityHighUse ? overUpdates_ + 1 : 0;
    underUpdates_ =
        requested < pool * PolyteQualityLowUse || requestedPages == 0 ? underUpdates_ + 1 : 0;
    if (overUpdates_ >= PolyteOverUpdates) {
        scale_ *= PolyteLowerQuality;
    } else if (underUpdates_ >= PolyteUnderUpdates) {
        scale_ *= PolyteRaiseQuality;
    }

    scale_ = math::Clamp(scale_, PolyteMinQuality, 1.0f);
    reducedUpdates_ = scale_ < 1.0f ? reducedUpdates_ + 1 : 0;
    return scale_;
}

} // namespace rocks::render

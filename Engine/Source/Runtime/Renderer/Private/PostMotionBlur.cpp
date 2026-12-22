#include <Renderer/PostMotionBlur.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/RenderView.h>

// motion blur의 켜는 조건·시간 배율·pass 계획이다(Docs/Design/Renderer 51.6절 PP3).
namespace rocks::render {

namespace {

// 이보다 작은 세기·최대 길이는 끔이다(UE IsMotionBlurEnabled).
constexpr float MinMotionBlurValue = 0.001f;
constexpr float PercentToFraction = 0.01f;
// 표본이 픽셀 양쪽으로 가므로 한쪽은 움직임의 절반이다.
constexpr float HalfBlur = 0.5f;
constexpr float MinRealDeltaTime = 1.0e-8f;
// 목표 프레임 시간의 이동 평균 가중이다.
constexpr float AverageDeltaWeight = 0.1f;
// 품질 하나마다 느는 표본 상한이다.
constexpr int32 SamplesPerQuality = 4;

bool Within(int32 value, int32 low, int32 high) noexcept {
    return value >= low && value <= high;
}

// NaN이면 거짓이다.
bool Inside(float value, float low, float high) noexcept {
    return value >= low && value <= high;
}

} // namespace

const char* ValidateMotionBlurSettings(const ViewMotionBlurSettings& settings,
                                       const PostMotionBlurSettings& blur) noexcept {
    if (!Within(settings.quality, 0, MaxMotionBlurQuality) ||
        !Inside(settings.scale, 0.0f, MaxMotionBlurScale) ||
        !Inside(settings.amount, -1.0f, 1.0f) ||
        !Inside(settings.max, -1.0f, MaxMotionBlurPercent) ||
        !Within(settings.targetFps, -1, MaxMotionBlurTargetFps) ||
        !Within(settings.directions, 1, MaxMotionBlurDirections) ||
        !Within(settings.visualizeMode, 0, MaxMotionBlurVisualizeMode)) {
        return "motion blur quality settings are out of range";
    }

    if (!(blur.amount >= 0.0f) || !math::IsFinite(blur.amount) ||
        !Inside(blur.max, 0.0f, MaxMotionBlurPercent) ||
        !Within(blur.targetFps, 0, MaxMotionBlurTargetFps) || !(blur.perObjectSize >= 0.0f) ||
        !math::IsFinite(blur.perObjectSize)) {
        return "motion blur amount, maximum, target frame rate or object size is out of range";
    }

    return nullptr;
}

PostMotionBlurSettings ResolveMotionBlurSettings(const ViewMotionBlurSettings& settings,
                                                 const PostMotionBlurSettings& blur) noexcept {
    PostMotionBlurSettings resolved = blur;
    resolved.amount = settings.amount >= 0.0f ? settings.amount : blur.amount * settings.scale;
    if (settings.max >= 0.0f) {
        resolved.max = settings.max;
    }

    if (settings.targetFps >= 0) {
        resolved.targetFps = settings.targetFps;
    }

    return resolved;
}

bool MotionBlurEnabled(const RenderView& view) noexcept {
    return view.postProcessing && view.motionBlur && view.realtimeUpdate &&
           !view.visualizeMotionBlur && view.motionBlurSettings.quality > 0 &&
           view.post.motionBlur.amount > MinMotionBlurValue &&
           view.post.motionBlur.max > MinMotionBlurValue;
}

MotionBlurTimeState NextMotionBlurTime(const MotionBlurTimeState& previous, int32 targetFps,
                                       float realDeltaTime, bool worldPaused,
                                       bool offlineRender) noexcept {
    if ((worldPaused && !offlineRender) || !(realDeltaTime > 0.0f)) {
        return previous;
    }

    const float delta = math::Max(realDeltaTime, MinRealDeltaTime);
    MotionBlurTimeState next;
    next.targetDeltaTime = targetFps > 0
                               ? 1.0f / static_cast<float>(targetFps)
                               : math::Lerp(previous.targetDeltaTime, delta, AverageDeltaWeight);
    next.timeScale = next.targetDeltaTime / delta;
    return next;
}

MotionBlurPlan PlanMotionBlur(const RenderView& view, IntVec2 velocitySize, IntVec2 colorSize,
                              float timeScale) noexcept {
    const ViewMotionBlurSettings& settings = view.motionBlurSettings;
    const PostMotionBlurSettings& blur = view.post.motionBlur;
    const float width = static_cast<float>(colorSize.x);
    const float height = static_cast<float>(colorSize.y);
    const float velocityWidth = static_cast<float>(velocitySize.x);
    constexpr float TileSide = static_cast<float>(MotionBlurTileSize);

    MotionBlurPlan plan;
    plan.velocitySize = velocitySize;
    plan.colorSize = colorSize;
    plan.tileCount = IntVec2((velocitySize.x + MotionBlurTileSize - 1) / MotionBlurTileSize,
                             (velocitySize.y + MotionBlurTileSize - 1) / MotionBlurTileSize);
    const float scale = timeScale * blur.amount * HalfBlur;
    // 부호화 velocity는 (이전 − 현재)이고 흐림은 (현재 − 이전) 방향이다.
    plan.velocityScale = Vec2(-width * scale, -height * scale);
    plan.velocityMax = width * HalfBlur * blur.max * PercentToFraction;
    plan.tileVelocityScale = velocityWidth / width / TileSide;
    plan.colorTileToVelocityTile = velocityWidth / width;
    plan.maxSampleCount = SamplesPerQuality * settings.quality;
    plan.directions = settings.directions;
    plan.scatter =
        settings.scatter || plan.velocityMax / TileSide > static_cast<float>(MotionBlurGatherTiles);
    plan.separable = settings.separable;
    plan.halfResGather = settings.halfResGather;
    plan.cameraMotionBlur = view.cameraMotionBlur;
    return plan;
}

} // namespace rocks::render

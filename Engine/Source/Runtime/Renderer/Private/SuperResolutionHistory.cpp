#include <Renderer/SuperResolutionHistory.h>

#include <Core/Math/MathUtility.h>

// temporal super resolution 이력의 수명 판단이다(Docs/Design/Renderer 54.2절 8항).
namespace rocks::render {

SuperResolutionHistoryPlan
PlanSuperResolutionHistory(const SuperResolutionHistoryState& read,
                           const SuperResolutionHistoryState& write,
                           const SuperResolutionHistoryRequest& request) noexcept {
    SuperResolutionHistoryPlan plan;
    plan.reset = request.reset || !read.valid || read.fullPrecision != request.fullPrecision ||
                 read.alpha != request.alpha;
    plan.flickerReset = request.flicker && !plan.reset && !read.flicker;

    // 같은 출력에서 화면 비율이 오르내리는 동안(동적 해상도) guide를 다시 만들지 않는다.
    plan.guideExtent = request.renderSize;
    if (read.valid && read.historySize == request.historySize) {
        plan.guideExtent = IntVec2(math::Max(plan.guideExtent.x, read.guideExtent.x),
                                   math::Max(plan.guideExtent.y, read.guideExtent.y));
    }

    plan.recreateColor = !write.valid || write.historySize != request.historySize ||
                         write.fullPrecision != request.fullPrecision;
    plan.recreateGuide = !write.valid || write.guideExtent != plan.guideExtent;
    plan.recreateUncertainty = request.alpha && (plan.recreateGuide || !write.alpha);
    plan.recreateFlicker = request.flicker && (plan.recreateGuide || !write.flicker);
    return plan;
}

} // namespace rocks::render

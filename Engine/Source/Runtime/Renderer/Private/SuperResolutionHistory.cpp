#include <Renderer/SuperResolutionHistory.h>

#include <Core/Math/MathUtility.h>

// temporal super resolution 이력의 수명 판단이다(Docs/Design/Renderer 54.2절 8항·54.4절 4항).
namespace rocks::render {

namespace {

// 남기는 벌이 시작하는 번호다.
constexpr uint32 FirstRetainedSlot = 2;

// 한 바퀴의 프레임 수다.
uint32 RetentionCycle(const SuperResolutionRetention& retention) noexcept {
    return retention.interval > 1 && retention.count > 0 ? retention.count * retention.interval
                                                         : retention.SlotCount();
}

uint32 RetentionSlot(const SuperResolutionRetention& retention, uint32 frame) noexcept {
    if (retention.count == 0 || retention.interval == 1) {
        return frame;
    }

    const uint32 within = frame % retention.interval;
    return within == 0 ? FirstRetainedSlot + frame / retention.interval : within & 1u;
}

} // namespace

bool CanReadSuperResolutionHistory(const SuperResolutionHistoryState& state,
                                   const SuperResolutionHistoryRequest& request) noexcept {
    return state.valid && state.fullPrecision == request.fullPrecision &&
           state.alpha == request.alpha;
}

SuperResolutionHistoryPlan
PlanSuperResolutionHistory(const SuperResolutionHistoryState& read,
                           const SuperResolutionHistoryState& write,
                           const SuperResolutionHistoryRequest& request) noexcept {
    SuperResolutionHistoryPlan plan;
    plan.reset = request.reset || !CanReadSuperResolutionHistory(read, request);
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
    plan.recreateCoverage = request.thinGeometry && (plan.recreateGuide || !write.thinGeometry);
    return plan;
}

SuperResolutionRetention MakeSuperResolutionRetention(bool enabled, uint32 frameCount,
                                                      uint32 frameInterval) noexcept {
    SuperResolutionRetention retention;
    if (enabled) {
        retention.count = math::Max((frameCount + 1u) & ~1u, 2u);
        retention.interval = frameInterval | 1u;
    }

    return retention;
}

SuperResolutionSlots PlanSuperResolutionSlots(const SuperResolutionRetention& retention,
                                              const SuperResolutionSequence& sequence) noexcept {
    const uint32 cycle = RetentionCycle(retention);
    SuperResolutionSlots slots;
    slots.next.frame = sequence.length == 0 ? 0 : (sequence.frame + 1) % cycle;
    slots.next.length = math::Min(sequence.length + 1, cycle);
    slots.write = RetentionSlot(retention, slots.next.frame);
    if (retention.count == 0 || sequence.length == 0) {
        return slots;
    }

    // 한 바퀴를 채우기 전에는 첫 프레임이다.
    uint32 chosen = 0;
    if (retention.interval == 1) {
        // 짝수 프레임 전만 고른다(jitter의 짝홀이 앞 프레임과 같다).
        const uint32 back = sequence.length > 2 ? (sequence.length - 1) / 2 * 2 : 0;
        chosen = (cycle + sequence.frame - back) % cycle;
    } else if (sequence.length >= cycle) {
        // 다음에 덮어쓸 남긴 프레임의 그다음 것이다. 한 간격 동안 바뀌지 않고, 덮어쓰는 프레임과
        // 겹치지 않는다.
        const uint32 interval = retention.interval;
        chosen = (sequence.frame + 2 * interval - 1) / interval * interval % cycle;
    }

    slots.resurrected = RetentionSlot(retention, chosen);
    slots.resurrects = chosen != sequence.frame;
    return slots;
}

} // namespace rocks::render

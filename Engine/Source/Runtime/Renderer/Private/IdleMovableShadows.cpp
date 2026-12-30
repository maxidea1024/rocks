#include <Renderer/IdleMovableShadows.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Renderer/RenderScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/ShadowSetup.h>

namespace rocks::render {

namespace {

// 결과를 만드는 간격(게임 초)이다.
constexpr double CountIntervalSeconds = 1.0;

} // namespace

IdleMovableShadows::IdleMovableShadows(Allocator& allocator) noexcept
    : report_(allocator), rows_(allocator) {
}

void IdleMovableShadows::Restart(double gameSeconds, float idleSeconds) noexcept {
    firstMark_ = 0;
    markCount_ = 0;
    nextCountSeconds_ = gameSeconds;
    idleSeconds_ = idleSeconds;
}

void IdleMovableShadows::BeginFrame(double gameSeconds, uint64 frame,
                                    const IdleMovableShadowSettings& settings) noexcept {
    isCounting_ = false;
    if (!IdleMovableShadowsEnabled) {
        return;
    }

    if (settings.seconds != idleSeconds_ || gameSeconds < lastSeconds_) {
        Restart(gameSeconds, settings.seconds);
        report_.casters.Clear();
        report_.casterCount = 0;
        report_.drawCount = 0;
    }

    const bool hasAdvanced = markCount_ == 0 || gameSeconds > lastSeconds_;
    lastSeconds_ = gameSeconds;
    if (!(settings.seconds > 0.0f) || !hasAdvanced) {
        return;
    }

    constexpr uint32 Capacity = MarkCount + 2;
    const double interval = static_cast<double>(idleSeconds_) / MarkCount;
    const Mark& newest = marks_[(firstMark_ + markCount_ + Capacity - 1) % Capacity];
    // 기준 시간에 닿은 표시 가운데 가장 새것만 남긴다.
    const double idleSince = gameSeconds - static_cast<double>(idleSeconds_);
    while (markCount_ > 1 && marks_[(firstMark_ + 1) % Capacity].seconds <= idleSince) {
        firstMark_ = (firstMark_ + 1) % Capacity;
        --markCount_;
    }

    if (markCount_ == 0 || (gameSeconds - newest.seconds >= interval && markCount_ < Capacity)) {
        marks_[(firstMark_ + markCount_) % Capacity] = {gameSeconds, frame};
        ++markCount_;
    }

    if (gameSeconds < nextCountSeconds_ || marks_[firstMark_].seconds > idleSince) {
        return;
    }

    nextCountSeconds_ = gameSeconds + CountIntervalSeconds;
    idleFrame_ = marks_[firstMark_].frame;
    warnDraws_ = settings.draws;
    rows_.Clear();
    report_.casters.Clear();
    report_.casterCount = 0;
    report_.drawCount = 0;
    isCounting_ = true;
}

Result<void> IdleMovableShadows::Count(const RenderScene& scene, const ShadowFrame& frame,
                                       Span<const ShadowCacheMode> modes) noexcept {
    if (!isCounting_) {
        return Result<void>::Success();
    }

    for (usize view = 0; view < modes.Size(); ++view) {
        if (modes[view] != ShadowCacheMode::Reuse) {
            continue;
        }

        const ShadowViewBatches& range = frame.ranges[view];
        if (auto added = rows_.TryAppend(
                frame.idleMovables.View().Slice(range.idleMovableOffset, range.idleMovableCount));
            !added) {
            return added;
        }
    }

    algo::Sort(rows_.View(), [](uint32 left, uint32 right) noexcept { return left < right; });
    // 같은 행이 이어진다. 물체마다 하나로 접으며 앞에서부터 다시 쓴다.
    Array<IdleMovableShadowCaster>& casters = report_.casters;
    for (usize index = 0; index < rows_.Size();) {
        const uint32 row = rows_[index];
        uint32 views = 0;
        while (index < rows_.Size() && rows_[index] == row) {
            ++views;
            ++index;
        }

        const RenderInstanceId instance{SlotHandle{row, scene.Generation(row)}};
        if (auto pushed = casters.TryPushBack({instance, views}); !pushed) {
            casters.Clear();
            return pushed;
        }
    }

    report_.drawCount = static_cast<uint32>(rows_.Size());
    report_.casterCount = static_cast<uint32>(casters.Size());
    algo::Sort(casters.View(), [](const IdleMovableShadowCaster& left,
                                  const IdleMovableShadowCaster& right) noexcept {
        return left.views != right.views ? left.views > right.views
                                         : left.instance.slot.index < right.instance.slot.index;
    });
    if (casters.Size() > IdleMovableShadowReport::MaxCasters) {
        // 줄이기만 하므로 실패하지 않는다.
        (void)casters.TryResize(IdleMovableShadowReport::MaxCasters);
    }

    rows_.Clear();
    if (!isWarned_ && report_.drawCount != 0 && report_.drawCount >= warnDraws_) {
        isWarned_ = true;
        Log::Warning(LogRenderer,
                     "{Objects} Movable meshes have not moved for {Seconds} seconds but are "
                     "redrawn into cached local shadows every frame ({Draws} caster and shadow "
                     "view pairs). If they never move, use Static or Stationary mobility; "
                     "render.shadow.list_idle_movables prints them.",
                     report_.casterCount, idleSeconds_, report_.drawCount);
    }

    return Result<void>::Success();
}

} // namespace rocks::render

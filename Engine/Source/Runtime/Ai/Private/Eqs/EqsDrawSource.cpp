#include "EqsDrawSource.h"

#include "../AiLog.h"

#include <Ai/Eqs/EqsDrawComponent.generated.h>
#include <Ai/Eqs/EqsDrawComponent.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/World.h>

namespace rocks::detail {

EqsDrawSource::EqsDrawSource(World& world, ObjectHandle component) noexcept
    : world_(world), component_(component) {
}

EqsDrawSource::~EqsDrawSource() {
    if (drawsLines_) {
        if (auto* lines = world_.GetSubsystem<LineBatchSubsystem>()) {
            (void)lines->RemoveSource(*this);
        }
    }

    if (drawsText_) {
        if (auto* texts = world_.GetSubsystem<DebugTextSubsystem>()) {
            (void)texts->RemoveSource(*this);
        }
    }
}

void EqsDrawSource::Attach() noexcept {
    if (auto* lines = world_.GetSubsystem<LineBatchSubsystem>()) {
        auto added = lines->AddSource(*this);
        drawsLines_ = added.IsOk();
        if (!added) {
            Log::Warning(LogEqs, "EQS items will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    if (auto* texts = world_.GetSubsystem<DebugTextSubsystem>()) {
        auto added = texts->AddSource(*this);
        drawsText_ = added.IsOk();
        if (!added) {
            Log::Warning(LogEqs, "EQS item labels will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }
}

void EqsDrawSource::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    (void)world_.With<EqsDrawComponent>(
        component_, [&](EqsDrawComponent& component) noexcept { component.DrawItems(out); });
}

void EqsDrawSource::DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept {
    (void)view;
    (void)world_.With<EqsDrawComponent>(
        component_, [&](EqsDrawComponent& component) noexcept { component.DrawLabels(out); });
}

} // namespace rocks::detail

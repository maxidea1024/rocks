#include "../AiLog.h"
#include "../Debugger/EqsItemMarks.h"
#include "EqsDrawSource.h"

#include <Ai/Eqs/EqsDrawComponent.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/LineBatcher.h>
#include <World/World.h>
#include <WorldIntegration/Rendering/EditorActorSelection.h>

namespace rocks {

namespace {

// UE ItemDrawRadius와 bLowRadius의 0.2배다(cm).
constexpr float EqsDrawnItemRadius = 30.0f;
constexpr float EqsDrawnSmallItemRadius = 6.0f;
constexpr usize EqsDrawnLabelBytes = 256;
// 공급자의 항목은 그 packet에만 남으므로 수명이 없다.
constexpr float EqsDrawnItemLifeTime = 0.0f;

// 그릴 item마다 function(item, location)을 부르고, 상한 때문에 빠진 item이 있으면 참이다.
template <class Function>
bool ForEachDrawnEqsItem(World& world, const EnvQueryRecord& record, const EqsDrawStyle& style,
                         Function&& function) noexcept {
    const usize count = style.drawFailedItems ? record.items.Size() : record.validCount;
    usize drawn = 0;
    for (usize item = 0; item < count; ++item) {
        const Optional<Vec3d> location = record.ItemLocation(world, item);
        if (!location.HasValue()) {
            continue;
        }

        if (drawn == EqsDrawComponent::MaxDrawnItems) {
            return true;
        }

        function(item, location.Value());
        ++drawn;
    }

    return false;
}

} // namespace

EqsDrawComponent::EqsDrawComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), allocator_(&allocator) {
}

EqsDrawComponent::~EqsDrawComponent() noexcept = default;

void EqsDrawComponent::Show(const SharedPtr<const EnvQueryRecord>& record,
                            const EqsDrawStyle& style) noexcept {
    if (record.Get() != record_.Get()) {
        record_ = record;
        warnedLimit_ = false;
    }

    style_ = style;
}

void EqsDrawComponent::Clear() noexcept {
    record_.Reset();
}

Result<void> EqsDrawComponent::OnRegister() noexcept {
    if (auto registered = SceneComponent::OnRegister(); !registered) {
        return registered;
    }

#if ROCKS_DEBUG_DRAWING
    auto made = UniquePtr<detail::EqsDrawSource>::TryMake(*allocator_, GetWorld(), Handle());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    source_ = Move(made.Value());
    source_->Attach();
#endif
    return Result<void>::Success();
}

void EqsDrawComponent::OnUnregister() noexcept {
    source_.Reset();
    SceneComponent::OnUnregister();
}

bool EqsDrawComponent::IsShown() const noexcept {
    if (!record_ || !IsVisible()) {
        return false;
    }

    World& world = GetWorld();
    return world.Kind() != WorldKind::Editor || !drawOnlyWhenSelected || style_.drawUnselected ||
           IsActorSelectedInEditor(world, GetOwner());
}

void EqsDrawComponent::DrawItems(LineBatcher& out) noexcept {
    if (!IsShown()) {
        return;
    }

    const detail::EqsItemMarks marks(*record_);
    const bool limited = ForEachDrawnEqsItem(
        GetWorld(), *record_, style_, [&](usize item, const Vec3d& location) noexcept {
            const float radius = marks.IsHighlighted(item, style_.highlightMode)
                                     ? EqsDrawnItemRadius
                                     : EqsDrawnSmallItemRadius;
            out.DrawSolidSphere(location, radius, marks.ColorOf(item), DebugDepthGroup::World,
                                EqsDrawnItemLifeTime);
        });
    if (limited && !warnedLimit_) {
        warnedLimit_ = true;
        Log::Warning(LogEqs, "Query [{Query}] has {Count} items; only the first {Limit} are drawn",
                     record_->query->Name(), record_->items.Size(), MaxDrawnItems);
    }
}

void EqsDrawComponent::DrawLabels(DebugTextBatch& out) const noexcept {
    if (!style_.drawLabels || !IsShown()) {
        return;
    }

    const detail::EqsItemMarks marks(*record_);
    (void)ForEachDrawnEqsItem(GetWorld(), *record_, style_,
                              [&](usize item, const Vec3d& location) noexcept {
                                  char buffer[EqsDrawnLabelBytes];
                                  FixedStringBuilder label(buffer);
                                  marks.AppendLabel(item, label);
                                  out.AddLabel(location, label.View());
                              });
}

} // namespace rocks

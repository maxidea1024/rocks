#include "MotionWarpDrawSource.h"

#include "MotionWarpingLog.h"
#include "MotionWarpingSettings.h"

#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Time/GameClock.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/ObjectName.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr double TargetAxisLength = 20.0;
constexpr usize TargetTextBytes = 320;
constexpr usize MissingTargetsTextBytes = 512;

// 경로와 목표는 캐릭터의 발밑과 몸 안을 지나므로 가려지지 않게 그린다.
constexpr DebugDepthGroup WarpDepth = DebugDepthGroup::Foreground;

} // namespace

MotionWarpDrawSource::MotionWarpDrawSource(World& world, ObjectHandle component,
                                           Allocator& allocator) noexcept
    : world_(world), component_(component), lines_(allocator), targets_(allocator) {
}

MotionWarpDrawSource::~MotionWarpDrawSource() {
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

void MotionWarpDrawSource::Attach() noexcept {
    if (auto* lines = world_.GetSubsystem<LineBatchSubsystem>()) {
        const auto added = lines->AddSource(*this);
        drawsLines_ = added.IsOk();
        if (!added) {
            Log::Warning(LogMotionWarping, "Motion warping paths will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    if (auto* texts = world_.GetSubsystem<DebugTextSubsystem>()) {
        const auto added = texts->AddSource(*this);
        drawsText_ = added.IsOk();
        if (!added) {
            Log::Warning(LogMotionWarping,
                         "The names of motion warping targets will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }
}

void MotionWarpDrawSource::BeginAdvance(const MotionWarpPlacement& before,
                                        const Transform3f& animated, const Transform3f& warped,
                                        const RootMotionModifierContext& context,
                                        bool startsPath) noexcept {
    targets_.Clear();
    RemoveOldLines();
    if (startsPath || !hasPath_) {
        animated_ = before;
        hasPath_ = true;
    }

    MotionWarpPathLine line;
    line.seconds = Now();
    line.animatedStart = animated_.MeshLocation();
    animated_.Move(animated, context);
    line.animatedEnd = animated_.MeshLocation();
    line.warpedStart = before.MeshLocation();
    MotionWarpPlacement after = before;
    after.Move(warped, context);
    line.warpedEnd = after.MeshLocation();
    (void)lines_.TryPushBack(line);
}

void MotionWarpDrawSource::EndPath() noexcept {
    targets_.Clear();
    hasPath_ = false;
}

void MotionWarpDrawSource::AddTarget(const MotionWarpDrawnTarget& target) noexcept {
    for (MotionWarpDrawnTarget& known : targets_) {
        if (known.name == target.name) {
            known = target;
            return;
        }
    }

    (void)targets_.TryPushBack(target);
}

void MotionWarpDrawSource::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    (void)world_.With<MotionWarpingComponent>(
        component_, [&](const MotionWarpingComponent& component) noexcept {
            if (!IsDrawing(component)) {
                return;
            }

            const double oldest = Now() - MotionWarpPathSeconds();
            for (const MotionWarpPathLine& line : lines_) {
                if (line.seconds >= oldest) {
                    out.DrawLine(line.animatedStart, line.animatedEnd, Color::Red(), WarpDepth);
                    out.DrawLine(line.warpedStart, line.warpedEnd, Color::Green(), WarpDepth);
                }
            }

            for (const MotionWarpDrawnTarget& target : targets_) {
                if (target.phase != MotionWarpWindowPhase::NoTarget &&
                    component.IsInWindow(target.name)) {
                    DrawTarget(target, out);
                }
            }
        });
}

void MotionWarpDrawSource::DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept {
    (void)view;
    (void)world_.With<MotionWarpingComponent>(
        component_, [&](const MotionWarpingComponent& component) noexcept {
            if (!IsDrawing(component)) {
                return;
            }

            char buffer[MissingTargetsTextBytes];
            FixedStringBuilder missing(buffer);
            bool isAnyMissing = false;
            for (const MotionWarpDrawnTarget& target : targets_) {
                if (!component.IsInWindow(target.name)) {
                    continue;
                }

                if (target.phase == MotionWarpWindowPhase::NoTarget) {
                    (void)missing.Append(isAnyMissing ? ", " : "Warp windows without a target: ");
                    AppendNameText(world_, target.name, missing);
                    isAnyMissing = true;
                } else {
                    WriteTarget(target, out);
                }
            }

            if (isAnyMissing) {
                (void)world_.With<Actor>(component.GetOwner(), [&](const Actor& owner) noexcept {
                    out.AddLabel(owner.ActorLocation(), missing.View(), Color::Red(),
                                 DebugTextAnchor::BottomCenter);
                });
            }
        });
}

double MotionWarpDrawSource::Now() const noexcept {
    return world_.Clock().GameTimeSeconds();
}

bool MotionWarpDrawSource::IsDrawing(const MotionWarpingComponent& component) noexcept {
    if (component.IsDrawingWarps()) {
        return true;
    }

    lines_.Clear();
    targets_.Clear();
    hasPath_ = false;
    return false;
}

void MotionWarpDrawSource::RemoveOldLines() noexcept {
    const double oldest = Now() - MotionWarpPathSeconds();
    usize count = 0;
    while (count < lines_.Size() && lines_[count].seconds < oldest) {
        ++count;
    }

    (void)lines_.TryRemoveAt(0, count);
}

Vec3d MotionWarpDrawSource::LocationOf(ObjectHandle scene) const noexcept {
    Vec3d location;
    (void)world_.With<SceneComponent>(
        scene, [&](const SceneComponent& value) noexcept { location = value.WorldLocation(); });
    return location;
}

void MotionWarpDrawSource::DrawTarget(const MotionWarpDrawnTarget& target,
                                      LineBatcher& out) const noexcept {
    const struct {
        Vec3d direction;
        Color color;
    } axes[] = {{Vec3d(1.0, 0.0, 0.0), Color::Red()},
                {Vec3d(0.0, 1.0, 0.0), Color::Green()},
                {Vec3d(0.0, 0.0, 1.0), Color::Blue()}};
    for (const auto& axis : axes) {
        const Vec3d offset = target.rotation.RotateVector(axis.direction) * TargetAxisLength;
        out.DrawLine(target.location, target.location + offset, axis.color, WarpDepth);
    }

    if (target.goal) {
        out.DrawLine(LocationOf(target.mesh), *target.goal, Color::Yellow(), WarpDepth);
    }
}

void MotionWarpDrawSource::WriteTarget(const MotionWarpDrawnTarget& target,
                                       DebugTextBatch& out) const noexcept {
    char buffer[TargetTextBytes];
    FixedStringBuilder text(buffer);
    AppendNameText(world_, target.name, text);
    const bool isWarping = target.phase == MotionWarpWindowPhase::Active;
    if (!isWarping) {
        (void)text.Append(target.isPausedByRule ? ": paused by a rule" : ": not warping");
    } else if (target.goal) {
        const Vec3d left = *target.goal - LocationOf(target.mesh);
        const Vec3d counted = left - target.ignoredHeight * Dot(left, target.ignoredHeight);
        (void)text.AppendFormat(": {:.1f} cm left", counted.Length());
    } else {
        (void)text.Append(": turning");
    }

    out.AddLabel(target.location, text.View(), isWarping ? Color::Yellow() : Color::White());
}

} // namespace rocks::detail

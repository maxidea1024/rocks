#include "IkGoalDrawSource.h"

#include "IkRigAnimationLog.h"

#include <Core/Math/Color.h>
#include <Core/Time/GameClock.h>
#include <IkRigAnimation/IkRigComponent.generated.h>
#include <IkRigAnimation/IkRigComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Debug/LineBatcher.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 상자의 반 크기와 축의 길이(cm)다. 상자는 UE의 DebugScale이고, 축은 상자 밖으로 나오게 길다.
constexpr double DrawnGoalExtent = 8.0;
constexpr double DrawnGoalAxisLength = 16.0;
constexpr Color DisabledGoalColor(128, 128, 128, 255);
constexpr usize UnusedGoalsTextBytes = 512;
constexpr usize GoalNameBytes = 256;

// 목표는 손과 발 안에 있을 때가 많으므로 메시에 가려지지 않게 그린다.
constexpr DebugDepthGroup GoalDepth = DebugDepthGroup::Foreground;

void DrawAxes(const IkGoalRecord& record, LineBatcher& out) noexcept {
    const struct {
        Vec3d direction;
        Color color;
    } axes[] = {{Vec3d(1.0, 0.0, 0.0), Color::Red()},
                {Vec3d(0.0, 1.0, 0.0), Color::Green()},
                {Vec3d(0.0, 0.0, 1.0), Color::Blue()}};
    for (const auto& axis : axes) {
        const Vec3d offset =
            record.targetRotation.RotateVector(axis.direction) * DrawnGoalAxisLength;
        out.DrawLine(record.targetPosition, record.targetPosition + offset, axis.color, GoalDepth);
    }
}

Color ColorOf(const IkGoalRecord& record) noexcept {
    return record.isEnabled ? Color::Yellow() : DisabledGoalColor;
}

void DrawRecord(const IkGoalRecord& record, LineBatcher& out) noexcept {
    const Color color = ColorOf(record);
    out.DrawBox(record.position, Vec3d(DrawnGoalExtent, DrawnGoalExtent, DrawnGoalExtent),
                record.rotation, color, 0.0f, GoalDepth, 0.0f);
    out.DrawLine(record.targetPosition, record.bonePosition, color, GoalDepth);
    DrawAxes(record, out);
}

} // namespace

IkGoalDrawSource::IkGoalDrawSource(World& world, ObjectHandle component,
                                   Allocator& allocator) noexcept
    : world_(world), component_(component), recorder_(allocator), unused_(allocator) {
}

IkGoalDrawSource::~IkGoalDrawSource() {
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

void IkGoalDrawSource::Attach() noexcept {
    if (auto* lines = world_.GetSubsystem<LineBatchSubsystem>()) {
        const auto added = lines->AddSource(*this);
        drawsLines_ = added.IsOk();
        if (!added) {
            Log::Warning(LogIkRigAnimation, "IK goals will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }

    if (auto* texts = world_.GetSubsystem<DebugTextSubsystem>()) {
        const auto added = texts->AddSource(*this);
        drawsText_ = added.IsOk();
        if (!added) {
            Log::Warning(LogIkRigAnimation, "IK goal names will not be drawn: {Error}",
                         ErrorCodeName(added.Error()));
        }
    }
}

IkGoalRecorder& IkGoalDrawSource::Recorder() noexcept {
    recorder_.SetTime(Now());
    return recorder_;
}

void IkGoalDrawSource::DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept {
    (void)view;
    (void)world_.With<IkRigComponent>(component_, [&](IkRigComponent& component) noexcept {
        if (IsDrawing(component)) {
            ForEachRecord(component,
                          [&](const IkGoalRecord& record) noexcept { DrawRecord(record, out); });
        }
    });
}

void IkGoalDrawSource::DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept {
    (void)view;
    (void)world_.With<IkRigComponent>(component_, [&](IkRigComponent& component) noexcept {
        if (!IsDrawing(component)) {
            return;
        }

        ForEachRecord(component, [&](const IkGoalRecord& record) noexcept {
            char buffer[GoalNameBytes];
            FixedStringBuilder name(buffer);
            AppendNameText(world_, record.goal, name);
            out.AddLabel(record.position, name.View(), ColorOf(record));
        });

        FindUnusedGoals(component);
        char buffer[UnusedGoalsTextBytes];
        FixedStringBuilder names(buffer);
        if (AppendUnusedGoals(names)) {
            (void)world_.With<Actor>(component.GetOwner(), [&](Actor& owner) noexcept {
                out.AddLabel(owner.ActorLocation(), names.View(), Color::Red(),
                             DebugTextAnchor::BottomCenter);
            });
        }
    });
}

double IkGoalDrawSource::Now() const noexcept {
    return world_.Clock().GameTimeSeconds();
}

bool IkGoalDrawSource::IsDrawing(const IkRigComponent& component) noexcept {
    if (component.IsDrawingGoals()) {
        return true;
    }

    recorder_.Clear();
    unused_.Clear();
    return false;
}

bool IkGoalDrawSource::IsRecorded(Name goal) const noexcept {
    const double now = Now();
    for (const IkGoalRecord& record : recorder_.Records()) {
        if (record.goal == goal && IkGoalRecorder::IsKept(record, now)) {
            return true;
        }
    }

    return false;
}

template <class Function>
void IkGoalDrawSource::ForEachRecord(const IkRigComponent& component,
                                     Function&& function) const noexcept {
    const double now = Now();
    for (const IkGoalRecord& record : recorder_.Records()) {
        if (component.HasGoal(record.goal) && IkGoalRecorder::IsKept(record, now)) {
            function(record);
        }
    }
}

void IkGoalDrawSource::FindUnusedGoals(const IkRigComponent& component) noexcept {
    for (usize index = unused_.Size(); index > 0; --index) {
        const Name goal = unused_[index - 1].goal;
        if (!component.HasGoal(goal) || IsRecorded(goal)) {
            (void)unused_.TryRemoveAt(index - 1);
        }
    }

    for (const IkGoal& goal : component.Goals()) {
        bool isKnown = IsRecorded(goal.name);
        for (const UnusedGoal& unused : unused_) {
            isKnown = isKnown || unused.goal == goal.name;
        }

        if (!isKnown) {
            (void)unused_.TryPushBack(UnusedGoal{goal.name, Now()});
        }
    }
}

bool IkGoalDrawSource::AppendUnusedGoals(StringBuilderBase& out) const noexcept {
    const double now = Now();
    bool isFirst = true;
    for (const UnusedGoal& unused : unused_) {
        if (now - unused.firstSeconds < IkGoalRecorder::KeptSeconds) {
            continue;
        }

        (void)out.Append(isFirst ? "Unused IK goals: " : ", ");
        AppendNameText(world_, unused.goal, out);
        isFirst = false;
    }

    return !isFirst;
}

} // namespace rocks::detail

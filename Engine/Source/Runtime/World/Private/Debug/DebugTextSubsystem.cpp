#include <World/Debug/DebugTextSubsystem.h>

#include "DebugTextSettings.h"

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Subsystem.h>
#include <World/TickScheduler.h>
#include <World/WorldLog.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::DebugTextSubsystem)

// World의 디버그 글자 목록이다(Docs/Design/EngineRuntime 45장 — UE HUD.cpp의 식).
namespace rocks {

namespace {

constinit CVar<int32> DebugTextMaxPerActorVar =
    cvar::Var("world.debug_text.max_per_actor", DebugTextDefaultMaxPerActor)
        .Help("Debug strings kept for one actor (UE r.DebugSafeZone.MaxDebugTextStringsPerActor). "
              "0 or less: no limit.");

// 네 채널이 모두 0이다(UE FColor::Transparent).
constexpr Color DebugTextUnsetColor(0, 0, 0, 0);

bool DebugTextIsFinite(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

} // namespace

Result<void> RegisterDebugTextSettings(config::ConfigContext& context) noexcept {
    if (auto region = context.RegisterConsoleRegion("world");
        !region && region.Error() != ErrorCode::AlreadyExists) {
        return region;
    }

    return context.Register(DebugTextMaxPerActorVar);
}

DebugTextSubsystem::DebugTextSubsystem(Allocator& allocator) noexcept
    : allocator_(allocator), entries_(allocator) {
}

DebugTextSubsystem::~DebugTextSubsystem() noexcept = default;

WorldSubsystemType DebugTextSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<DebugTextSubsystem>();
    type.name = "DebugText";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<DebugTextSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> DebugTextSubsystem::Initialize(World& world) noexcept {
    world_ = &world;
    return Result<void>::Success();
}

void DebugTextSubsystem::Deinitialize(World& world) noexcept {
    (void)world;
    entries_.Clear();
    world_ = nullptr;
}

void DebugTextSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    const uint64 frame = world.Clock().FrameIndex();
    // 디버그 단일 스텝 프레임은 pause가 아니다(World::IsFramePaused).
    const float elapsed = world.IsFramePaused() ? 0.0f : static_cast<float>(context.deltaSeconds);
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        DebugTextEntry& entry = entries_[index];
        if (!entry.baseActor.IsNull()) {
            const Result<ActorState> state = world.GetActorState(entry.baseActor);
            if (!state || state.Value() == ActorState::PendingDestroy) {
                continue;
            }
        }

        const bool aging = entry.shown || entry.frame + DebugTextUnshownKeepFrames < frame;
        if (aging && entry.remainingSeconds != DebugTextPersistent) {
            const float remaining = entry.remainingSeconds - elapsed;
            if (remaining <= 0.0f) {
                continue;
            }

            entry.remainingSeconds = remaining;
        }

        if (kept != index) {
            entries_[kept] = Move(entry);
        }

        ++kept;
    }

    // 범위가 목록 안이라 실패하지 않는다.
    (void)entries_.TryRemoveAt(kept, entries_.Size() - kept);
}

Result<void> DebugTextSubsystem::Add(const Vec3d& location, StringView text,
                                     const DebugTextOptions& options) noexcept {
    if (world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.IsEmpty()) {
        Remove(options.baseActor);
        return Result<void>::Success();
    }

    if (!DebugTextIsFinite(location) || !math::IsFinite(options.duration) ||
        !math::IsFinite(options.fontScale) || options.fontScale <= 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Vec3d worldLocation = location;
    if (!options.baseActor.IsNull()) {
        if (world_->IsPendingDestroy(options.baseActor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Result<Vec3d> origin = world_->With<Actor>(
            options.baseActor, [](const Actor& actor) noexcept { return actor.ActorLocation(); });
        if (!origin) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        worldLocation = origin.Value() + location;
    }

    const Group group = FindGroup(options.baseActor);
    if (const int32 limit = MaxPerActor(); limit > 0 && group.count >= static_cast<usize>(limit)) {
        if (!warnedActorLimit_) {
            warnedActorLimit_ = true;
            Log::Warning(LogWorld,
                         "World {World}: one actor has {Limit} debug strings; more are not added "
                         "(world.debug_text.max_per_actor)",
                         world_->Name(), limit);
        }

        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (entries_.Size() >= DebugTextMaxEntries) {
        if (!warnedWorldLimit_) {
            warnedWorldLimit_ = true;
            Log::Warning(LogWorld,
                         "World {World}: {Limit} debug strings are shown; more are not added",
                         world_->Name(), DebugTextMaxEntries);
        }

        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    DebugTextEntry entry(allocator_);
    if (auto copied = entry.text.TryAssign(text); !copied) {
        return copied;
    }

    entry.id = nextId_;
    entry.location = worldLocation;
    entry.color = options.color == DebugTextUnsetColor ? Color::White() : options.color;
    entry.fontScale = options.fontScale;
    entry.drawShadow = options.drawShadow;
    entry.remainingSeconds = options.duration;
    entry.baseActor = options.baseActor;
    entry.frame = world_->Clock().FrameIndex();
    const usize position = group.count > 0 ? group.first + group.count : entries_.Size();
    if (auto inserted = entries_.TryInsert(Move(entry), position); !inserted) {
        return inserted;
    }

    ++nextId_;
    return Result<void>::Success();
}

void DebugTextSubsystem::Remove(ObjectHandle baseActor) noexcept {
    const Group group = FindGroup(baseActor);
    // 범위가 목록 안이라 실패하지 않는다.
    (void)entries_.TryRemoveAt(group.first, group.count);
}

void DebugTextSubsystem::Clear() noexcept {
    entries_.Clear();
}

void DebugTextSubsystem::NoteShown() noexcept {
    for (DebugTextEntry& entry : entries_) {
        entry.shown = true;
    }
}

DebugTextSubsystem::Group DebugTextSubsystem::FindGroup(ObjectHandle baseActor) const noexcept {
    Group group;
    while (group.first < entries_.Size() && entries_[group.first].baseActor != baseActor) {
        ++group.first;
    }

    while (group.first + group.count < entries_.Size() &&
           entries_[group.first + group.count].baseActor == baseActor) {
        ++group.count;
    }

    return group;
}

int32 DebugTextSubsystem::MaxPerActor() const noexcept {
    // 설정 문맥이 없는 World(시험·도구)에는 CVar가 없다.
    if (world_->Settings() == nullptr) {
        return DebugTextDefaultMaxPerActor;
    }

    return DebugTextMaxPerActorVar.Get(world_->CVarScope());
}

} // namespace rocks

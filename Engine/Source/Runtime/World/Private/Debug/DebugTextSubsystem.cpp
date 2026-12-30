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
    : allocator_(allocator), entries_(allocator), sourceBatch_(allocator), sources_(allocator) {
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
    sourceBatch_.Clear();
    world_ = nullptr;
}

void DebugTextSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    (void)world;
    (void)context;
    RemoveExpired();
}

bool DebugTextSubsystem::IsExpired(const DebugTextEntry& entry) const noexcept {
    if (!entry.baseActor.IsNull()) {
        const Result<ActorState> state = world_->GetActorState(entry.baseActor);
        if (!state || state.Value() == ActorState::PendingDestroy) {
            return true;
        }
    }

    if (entry.duration == DebugTextPersistent) {
        return false;
    }

    const GameClock& clock = world_->Clock();
    if (!entry.shown && entry.frame + DebugTextUnshownKeepFrames >= clock.FrameIndex()) {
        return false;
    }

    // −1이 아닌 음수는 0과 같다(UE).
    // 정밀도를 맞춘다. 한 프레임 시간을 그대로 넘긴 글자가 반올림 때문에 한 번 더 보이지 않는다.
    return static_cast<float>(clock.GameTimeSeconds() - entry.startSeconds) >=
           math::Max(entry.duration, 0.0f);
}

void DebugTextSubsystem::RemoveExpired() noexcept {
    usize kept = 0;
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (IsExpired(entries_[index])) {
            continue;
        }

        if (kept != index) {
            entries_[kept] = Move(entries_[index]);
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

    const int32 limit = MaxPerActor();
    const auto isGroupFull = [limit](const Group& group) noexcept {
        return limit > 0 && group.count >= static_cast<usize>(limit);
    };
    Group group = FindGroup(options.baseActor);
    if (isGroupFull(group) || entries_.Size() >= DebugTextMaxEntries) {
        // Actor Tick은 이 Subsystem의 Tick보다 앞이다. 지난 글자를 빼고 다시 센다.
        RemoveExpired();
        group = FindGroup(options.baseActor);
    }

    if (isGroupFull(group)) {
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
    entry.duration = options.duration;
    entry.baseActor = options.baseActor;
    entry.frame = world_->Clock().FrameIndex();
    entry.startSeconds = world_->Clock().GameTimeSeconds();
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
    if (world_ == nullptr) {
        return;
    }

    // 처음 보인 프레임도 보인 시간에 넣는다(UE는 그린 바로 뒤에 그 프레임의 시간을 뺀다).
    const double start = world_->Clock().GameTimeSeconds() - world_->LastStep().deltaSeconds;
    for (DebugTextEntry& entry : entries_) {
        if (!entry.shown) {
            entry.shown = true;
            entry.startSeconds = start;
        }
    }

    RemoveExpired();
}

Result<void> DebugTextSubsystem::AddSource(DebugTextSource& source) noexcept {
    return sources_.Add(source);
}

Result<void> DebugTextSubsystem::RemoveSource(DebugTextSource& source) noexcept {
    return sources_.Remove(source);
}

void DebugTextSubsystem::DrawSources(const DebugDrawView* view) noexcept {
    sourceBatch_.Clear();
#if ROCKS_DEBUG_DRAWING
    if (view == nullptr) {
        return;
    }

    sources_.ForEach([&](DebugTextSource& source) noexcept {
        source.DrawDebugText(*view, sourceBatch_);
        // 끝내지 않은 줄과 단에 다음 공급자의 글이 붙지 않게 한다.
        sourceBatch_.EndColumns();
    });
    if (sourceBatch_.IsIncomplete() && !warnedSourceBatch_) {
        warnedSourceBatch_ = true;
        Log::Warning(LogWorld,
                     "World {World}: some debug labels are not shown (at most {Limit} per view)",
                     world_ != nullptr ? world_->Name() : StringView(""), DebugTextBatchMaxItems);
    }
#else
    (void)view;
#endif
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

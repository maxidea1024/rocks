#include <World/Debug/LineBatchSubsystem.h>

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Time/GameClock.h>
#include <World/Subsystem.h>
#include <World/TickScheduler.h>

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LineBatchSubsystem)

// World 디버그 line batcher 넷이다(Docs/Design/Renderer 39.5d절 RS13d1).
namespace rocks {

LineBatchSubsystem::LineBatchSubsystem(Allocator& allocator) noexcept
    : world_(allocator), worldPersistent_(allocator), foreground_(allocator),
      foregroundPersistent_(allocator),
      batchers_{&world_, &worldPersistent_, &foreground_, &foregroundPersistent_} {
}

LineBatchSubsystem::~LineBatchSubsystem() noexcept = default;

WorldSubsystemType LineBatchSubsystem::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<LineBatchSubsystem>();
    type.name = "LineBatch";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<LineBatchSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    return type;
}

Result<void> LineBatchSubsystem::Initialize(World& world) noexcept {
    for (LineBatcher* batcher : batchers_) {
        batcher->SetClock(&world.Clock());
    }

    return Result<void>::Success();
}

void LineBatchSubsystem::OnTick(World& world, const TickContext& context) noexcept {
    const uint64 frame = world.Clock().FrameIndex();
    if (frame > LineBatcherTransientKeepFrames) {
        world_.RemoveBefore(frame - LineBatcherTransientKeepFrames);
        foreground_.RemoveBefore(frame - LineBatcherTransientKeepFrames);
    }

    // 디버그 단일 스텝 프레임은 pause가 아니므로 수명이 준다(World::IsFramePaused).
    if (!world.IsFramePaused()) {
        const float seconds = static_cast<float>(context.deltaSeconds);
        worldPersistent_.Tick(seconds);
        foregroundPersistent_.Tick(seconds);
    }
}

void LineBatchSubsystem::FlushPersistent() noexcept {
    worldPersistent_.Flush();
    foregroundPersistent_.Flush();
}

void LineBatchSubsystem::FlushTransient() noexcept {
    world_.Flush();
    foreground_.Flush();
}

bool LineBatchSubsystem::IsEmpty() const noexcept {
    for (const LineBatcher* batcher : batchers_) {
        if (!batcher->IsEmpty()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks

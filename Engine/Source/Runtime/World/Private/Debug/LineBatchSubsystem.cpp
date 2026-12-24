#include <World/Debug/LineBatchSubsystem.h>

#include <Base/Compiler.h>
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
      batchers_{&world_, &worldPersistent_, &foreground_, &foregroundPersistent_},
      sourceBatcher_(allocator), sources_(allocator) {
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

    sourceBatcher_.SetClock(&world.Clock());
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

Result<void> LineBatchSubsystem::AddSource(DebugDrawSource& source) noexcept {
    if (drawingSources_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (const DebugDrawSource* existing : sources_) {
        if (existing == &source) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return sources_.TryPushBack(&source);
}

Result<void> LineBatchSubsystem::RemoveSource(DebugDrawSource& source) noexcept {
    if (drawingSources_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    for (usize index = 0; index < sources_.Size(); ++index) {
        if (sources_[index] == &source) {
            // 부르는 차례를 지킨다.
            for (usize next = index + 1; next < sources_.Size(); ++next) {
                sources_[next - 1] = sources_[next];
            }

            (void)sources_.TryPopBack();
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void LineBatchSubsystem::DrawSources(const DebugDrawView* view) noexcept {
    sourceBatcher_.Flush();
#if ROCKS_DEBUG_DRAWING
    if (view == nullptr) {
        return;
    }

    drawingSources_ = true;
    for (DebugDrawSource* source : sources_) {
        source->DrawDebug(*view, sourceBatcher_);
    }

    drawingSources_ = false;
#else
    (void)view;
#endif
}

} // namespace rocks

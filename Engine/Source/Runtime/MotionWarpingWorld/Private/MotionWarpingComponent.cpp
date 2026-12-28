#include "MotionWarpDrawSource.h"
#include "MotionWarpingLog.h"
#include "MotionWarpingSettings.h"
#include "MotionWarpingState.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <MotionWarping/MotionWarpWindowEnd.generated.h>
#include <MotionWarpingWorld/MotionWarpWindowInfo.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.generated.h>
#include <MotionWarpingWorld/MotionWarpingComponent.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/World.h>

// 등록과 알림이다(Docs/Design/MotionWarping 4.3절).
namespace rocks {

MotionWarpingComponent::MotionWarpingComponent(Allocator& allocator) noexcept
    : Component(allocator), beforeUpdate(allocator), windowBegan(allocator), windowEnded(allocator),
      scriptWindowBegan(allocator), scriptWindowEnded(allocator), allocator_(&allocator),
      targets_(allocator) {
    // 재생을 살필 때만 켠다.
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

MotionWarpingComponent::~MotionWarpingComponent() noexcept = default;

Result<void> MotionWarpingComponent::EnsureState() noexcept {
    if (state_) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<detail::MotionWarpingState>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    state_ = Move(made.Value());
    return Result<void>::Success();
}

Result<void> MotionWarpingComponent::OnRegister() noexcept {
    if (auto registered = Component::OnRegister(); !registered) {
        return registered;
    }

    // World는 목록의 앞 하나에만 움직임을 맡긴다.
    World& world = GetWorld();
    bool isSecond = false;
    (void)world.With<Actor>(GetOwner(), [&](const Actor& actor) noexcept {
        for (const ObjectHandle component : actor.Components()) {
            if (component == Handle()) {
                return;
            }

            isSecond = isSecond || world
                                       .With<MotionWarpingComponent>(
                                           component, [](const MotionWarpingComponent&) noexcept {})
                                       .IsOk();
        }
    });
    if (isSecond) {
        Log::Warning(LogMotionWarping,
                     "Motion warping component #{Component} is not used because another one comes "
                     "first on its actor",
                     Handle().slot);
    }

    UpdateTargetEdges();
#if ROCKS_DEBUG_DRAWING
    if (auto made = UniquePtr<detail::MotionWarpDrawSource>::TryMake(*allocator_, world, Handle(),
                                                                     *allocator_)) {
        drawing_ = Move(made.Value());
        drawing_->Attach();
    } else {
        Log::Warning(LogMotionWarping,
                     "Motion warping component #{Component} will not be drawn: {Error}",
                     Handle().slot, ErrorCodeName(made.Error()));
    }
#endif
    return Result<void>::Success();
}

void MotionWarpingComponent::OnUnregister() noexcept {
    drawing_.Reset();
    if (state_) {
        World& world = GetWorld();
        state_->edges.Clear(world);
        for (const ObjectHandle followed : state_->followed) {
            (void)world.RemoveTickPrerequisite({Handle()}, {followed}, TickEdgeSource::Framework);
        }

        state_->followed.Clear();
        state_->playbacks.Clear();
        state_->advance.Clear();
    }

    Component::OnUnregister();
}

void MotionWarpingComponent::SetDrawsWarps(bool draws) noexcept {
    drawsWarps = draws;
}

bool MotionWarpingComponent::IsDrawingWarps() const noexcept {
    return drawing_ && (drawsWarps || DrawsAllMotionWarps());
}

void MotionWarpingComponent::OnDisable() noexcept {
    InterruptAll();
    Component::OnDisable();
}

void MotionWarpingComponent::SendNotices() noexcept {
    if (!state_ || state_->isSendingNotices) {
        return;
    }

    state_->isSendingNotices = true;
    // 처리기가 컴포넌트를 끄거나 구간을 끄면 뒤에 더 쌓인다.
    for (usize index = 0; index < state_->notices.Size() && HasWorld(); ++index) {
        const detail::MotionWarpNotice notice = state_->notices[index];
        World& world = GetWorld();
        const EventContext context{world.Objects(), world.Access(), Handle()};
        const WeakObjectRef<MotionWarpingComponent> self(Handle());
        if (notice.isBegin) {
            windowBegan.Broadcast(context, self, notice.window);
        } else {
            windowEnded.Broadcast(context, self, notice.window, notice.reason);
        }

        SendScriptNotice(notice.window, notice.isBegin, notice.reason);
    }

    state_->notices.Clear();
    state_->isSendingNotices = false;
}

} // namespace rocks

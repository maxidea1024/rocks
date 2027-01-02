#include "ScreenCanvasComponentSource.h"

#include <Core/Diagnostics/Log.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <InputActions/InputKey.h>
#include <ScreenCanvas/ScreenCanvas.h>
#include <ScreenCanvas/ScreenHitEvent.h>
#include <ScreenCanvasBase/ScreenCanvasComponent.generated.h>
#include <World/World.h>

#include "ScreenCanvasComponentPainter.h"

namespace rocks {

namespace {

constexpr LogCategory LogScreenCanvasSource{"ScreenCanvas"};

// player의 PlayerController와 Pawn을 info에 적는다. 없으면 null로 남는다.
void FindPlayer(World& world, ObjectHandle player, ScreenDrawInfo& info) noexcept {
    const auto* const gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    for (const ObjectHandle controller : gameplay->Controllers()) {
        bool found = false;
        // PlayerController가 아닌 Controller는 건너뛴다.
        (void)world.With<PlayerController>(controller, [&](PlayerController& value) noexcept {
            found = value.PlayerHandle() == player;
            if (found) {
                info.controller = WeakObjectRef<PlayerController>(controller);
                info.playerPawn = WeakObjectRef<Pawn>(value.PawnHandle());
            }
        });
        if (found) {
            return;
        }
    }
}

} // namespace

ScreenCanvasComponentSource::ScreenCanvasComponentSource(World& world, ObjectHandle component,
                                                         Allocator& allocator) noexcept
    : world_(world), allocator_(allocator), component_(component) {
    (void)RefreshPriority();
}

bool ScreenCanvasComponentSource::RefreshPriority() noexcept {
    const int32 before = priority_;
    (void)world_.With<ScreenCanvasComponent>(
        component_, [&](ScreenCanvasComponent& value) noexcept { priority_ = value.priority; });
    return priority_ != before;
}

void ScreenCanvasComponentSource::DrawScreen(ScreenCanvas& canvas) noexcept {
    ScreenDrawInfo info;
    info.size = canvas.Size();
    info.dpiScale = canvas.DpiScale();
    info.playerIndex = static_cast<int32>(canvas.PlayerIndex());
    info.viewLocation = canvas.ViewLocation();
    FindPlayer(world_, canvas.Player(), info);

    ScreenCanvasComponentPainter painter(canvas, allocator_);
    // 없어졌거나 꺼진 컴포넌트는 그리지 않는다.
    const auto drawn =
        world_.With<ScreenCanvasComponent>(component_, [&](ScreenCanvasComponent& value) noexcept {
            return value.IsDrawable() ? value.DrawScreen(painter, info) : Result<void>::Success();
        });
    if (!painter.Finish() && !warnedScopes_) {
        warnedScopes_ = true;
        Log::Warning(LogScreenCanvasSource,
                     "World {World}: ReceiveDrawScreen of a screen canvas component does not pair "
                     "PushClip and PushTransform with Pop",
                     world_.Name());
    }

    if (!drawn && !warnedFailure_) {
        warnedFailure_ = true;
        Log::Warning(LogScreenCanvasSource,
                     "World {World}: ReceiveDrawScreen of a screen canvas component failed: "
                     "{Error}",
                     world_.Name(), ErrorCodeName(drawn.Error()));
    }
}

void ScreenCanvasComponentSource::OnHitArea(const ScreenHitEvent& event) noexcept {
    ScreenAreaHit hit(allocator_);
    hit.kind = event.kind;
    hit.controller = WeakObjectRef<PlayerController>(event.controller);
    hit.source = event.source;
    hit.finger = event.finger;
    hit.position = event.position;
    hit.inside = event.inside;
    hit.cancelled = event.cancelled;
    auto sent = hit.name.TryAssign(event.name);
    if (sent && event.key.IsValid()) {
        sent = hit.button.TryAssign(input::InputKeyName(event.key));
    }

    if (sent) {
        sent = world_.With<ScreenCanvasComponent>(
            component_, [&](ScreenCanvasComponent& value) noexcept {
                return value.IsDrawable() ? value.NotifyHitArea(hit) : Result<void>::Success();
            });
    }

    // 없어진 컴포넌트는 다음 그리기에서 빠진다. 알릴 것이 없다.
    const bool gone =
        !sent && (sent.Error() == ErrorCode::NotFound || sent.Error() == ErrorCode::StaleHandle);
    if (!sent && !gone && !warnedFailure_) {
        warnedFailure_ = true;
        Log::Warning(LogScreenCanvasSource,
                     "World {World}: ReceiveHitArea of a screen canvas component failed: {Error}",
                     world_.Name(), ErrorCodeName(sent.Error()));
    }
}

} // namespace rocks

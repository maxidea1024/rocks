// PlayerController의 화면 ↔ World 함수다(Docs/Design/TouchInput.ko.md 5.5절).
#include <Gameplay/PlayerController.h>

#include <World/Physics/WorldCollision.h>
#include <World/World.h>

namespace rocks {

namespace {

// 한 자리에서 건너뛰는 파괴 대기 컴포넌트의 수다.
constexpr uint32 MaxScreenHitSkips = 16;

} // namespace

void PlayerController::SetSceneView(const PlayerSceneView* view) noexcept {
    hasSceneView_ = view != nullptr;
    if (view != nullptr) {
        sceneView_ = *view;
    }
}

bool PlayerController::GetMousePosition(float& x, float& y) const noexcept {
    if (inputSource_ == nullptr || !inputSource_->HasMousePosition()) {
        return false;
    }

    x = inputSource_->MouseX();
    y = inputSource_->MouseY();
    return true;
}

void PlayerController::GetViewportSize(int32& x, int32& y) const noexcept {
    x = gameViewportSize_.x;
    y = gameViewportSize_.y;
}

bool PlayerController::DeprojectScreenPosition(Vec2 pixel, Vec3d& start,
                                               Vec3d& direction) const noexcept {
    return hasSceneView_ && sceneView_.RayThrough(pixel, start, direction);
}

bool PlayerController::ProjectWorldLocation(const Vec3d& world, Vec2& pixel) const noexcept {
    return hasSceneView_ && sceneView_.Project(world, pixel);
}

bool PlayerController::HitResultAtScreenPosition(Vec2 pixel, const QueryFilter& filter,
                                                 bool traceComplex, HitResult& hit) const noexcept {
    hit = HitResult{};
    Vec3d start;
    Vec3d direction;
    if (!hasSceneView_ || !sceneView_.Contains(pixel) ||
        !sceneView_.RayThrough(pixel, start, direction)) {
        return false;
    }

    // 파괴 요청한 컴포넌트의 body는 프레임 끝까지 남는다. UE는 바로 등록을 풀므로 그 뒤의 것을
    // 맞힌다.
    World& world = GetWorld();
    ObjectHandle skipped[MaxScreenHitSkips];
    QueryParams params;
    params.traceTag = "ScreenPosition";
    params.traceComplex = traceComplex;
    for (uint32 count = 0;; ++count) {
        params.ignoreComponents = Span<const ObjectHandle>(skipped, count);
        if (!LineTraceFirst(world, start, start + direction * hitResultTraceDistance, filter,
                            params, hit)) {
            return false;
        }

        if (!world.IsPendingDestroy(hit.component) && !world.IsPendingDestroy(hit.actor)) {
            return true;
        }

        if (count == MaxScreenHitSkips) {
            hit = HitResult{};
            return false;
        }

        skipped[count] = hit.component;
    }
}

bool PlayerController::HitResultUnderCursor(const QueryFilter& filter, bool traceComplex,
                                            HitResult& hit) const noexcept {
    hit = HitResult{};
    return playerInput_.HasMousePosition() &&
           HitResultAtScreenPosition(Vec2(playerInput_.MouseX(), playerInput_.MouseY()), filter,
                                     traceComplex, hit);
}

bool PlayerController::HitResultUnderFinger(uint32 finger, const QueryFilter& filter,
                                            bool traceComplex, HitResult& hit) const noexcept {
    hit = HitResult{};
    return playerInput_.IsTouchDown(finger) &&
           HitResultAtScreenPosition(Vec2(playerInput_.TouchX(finger), playerInput_.TouchY(finger)),
                                     filter, traceComplex, hit);
}

} // namespace rocks

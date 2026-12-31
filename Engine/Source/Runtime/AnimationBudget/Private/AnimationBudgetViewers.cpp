#include "AnimationBudgetViewers.h"

#include <Core/Math/MathUtility.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <Gameplay/PlayerSceneView.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/World.h>

namespace rocks {

namespace {

// 거리로 정하는 중요도의 바닥이다. 0이면 updateOffScreen인 것이 화면 밖의 후보에서 빠진다(UE
// UE_SMALL_NUMBER).
constexpr double MinCalculatedSignificance = 1.0e-8;

// 이 프로세스의 플레이어마다 visit(controller)를 부른다.
template <class Visit>
void ForEachLocalPlayer(World& world, Visit&& visit) noexcept {
    const auto* const gameplay = world.GetSubsystem<GameplayWorldSubsystem>();
    if (gameplay == nullptr) {
        return;
    }

    // visit가 부르는 게임 코드가 목록을 바꿀 수 있어서 매번 다시 읽는다.
    for (usize index = 0; index < gameplay->Controllers().Size(); ++index) {
        (void)world.With<PlayerController>(gameplay->Controllers()[index],
                                           [&](PlayerController& controller) noexcept {
                                               if (controller.IsLocalPlayerController()) {
                                                   visit(controller);
                                               }
                                           });
    }
}

} // namespace

void AnimationBudgetViewers::GatherPlaces(World& world) noexcept {
    places_.Clear();
    ForEachLocalPlayer(world, [&](PlayerController& controller) noexcept {
        Vec3d location;
        Rotator<double> rotation;
        if (controller.PlayerViewPoint(location, rotation)) {
            // 넣지 못한 플레이어는 이번 프레임에 없는 것으로 본다.
            (void)places_.TryPushBack(location);
        }
    });
}

void AnimationBudgetViewers::GatherViews(World& world) noexcept {
    views_.Clear();
    missesViews_ = false;
    ForEachLocalPlayer(world, [&](PlayerController& controller) noexcept {
        if (const PlayerSceneView* const view = controller.SceneView(); view != nullptr) {
            missesViews_ |= !views_.TryPushBack(view);
        }
    });
}

float AnimationBudgetViewers::SignificanceAt(const Vec3d& location,
                                             double maxDistance) const noexcept {
    double significance = MinCalculatedSignificance;
    for (const Vec3d& place : places_) {
        const double share = (location - place).LengthSquared() / (maxDistance * maxDistance);
        significance = math::Max(significance, 1.0 - share);
    }

    return static_cast<float>(significance);
}

bool AnimationBudgetViewers::CanSee(const PrimitiveComponent& component,
                                    double margin) const noexcept {
    if (!component.IsVisible() && !component.CastsHiddenShadow()) {
        return false;
    }

    if (views_.IsEmpty() || missesViews_) {
        return true;
    }

    ComponentBounds bounds = component.Bounds();
    bounds.boxExtent += Vec3d(margin, margin, margin);
    for (const PlayerSceneView* const view : views_) {
        if (view->MightSee(bounds)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

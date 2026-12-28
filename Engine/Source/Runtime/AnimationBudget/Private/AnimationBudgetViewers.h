#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

class PrimitiveComponent;
struct PlayerSceneView;
class World;

// 이 프로세스의 플레이어가 어디에서 무엇을 보는지다(Docs/Design/AnimationBudget 2.3절). 배분할
// 때마다 다시 모은다. 플레이어가 는 프레임에만 할당한다.
class AnimationBudgetViewers {
public:
    explicit AnimationBudgetViewers(Allocator& allocator) noexcept
        : places_(allocator), views_(allocator) {
    }

    // 플레이어의 자리를 모은다. 게임 코드가 돌 수 있다.
    void GatherPlaces(World& world) noexcept;

    // 플레이어의 화면 시점을 모은다. 게임 코드가 돌면 무효다.
    void GatherViews(World& world) noexcept;

    // 거리로 정하는 중요도다(3.2절). 가장 가까운 플레이어의 값이다. 플레이어가 없으면 가장 작은
    // 값이다.
    float SignificanceAt(const Vec3d& location, double maxDistance) const noexcept;

    // 그려지는 컴포넌트이고, 상자를 margin만큼 키운 것이 어느 화면에라도 들어올 수 있는지다. 화면
    // 시점이 하나도 없으면 그려지는지만 본다.
    bool CanSee(const PrimitiveComponent& component, double margin) const noexcept;

private:
    Array<Vec3d> places_;
    Array<const PlayerSceneView*> views_;
    // 메모리가 없어 넣지 못한 시점이 있다. 누가 볼지 모르므로 그려지는 것은 모두 보인다고 한다.
    bool missesViews_ = false;
};

} // namespace rocks

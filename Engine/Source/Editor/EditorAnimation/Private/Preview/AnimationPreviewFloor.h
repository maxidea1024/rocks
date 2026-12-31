#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>

namespace rocks::editor {

// 걷는 캐릭터를 미리 보기의 바닥 안에 둔다(Docs/Design/AnimationGraph 23.5절). 바닥은 원점에 중심을
// 둔 반지름 radius(cm)의 원판이다. at이 밖이면 반대쪽 가장자리로 옮긴 자리를, 안이면 at을 준다.
// 가장자리를 넘은 거리만큼 안으로 더 들어가므로 걸음이 이어진다. radius가 0 이하면 at 그대로다.
//
// 사용 예:
//   WrapOntoPreviewFloor(Vec2d(1010.0, 0.0), 1000.0);   // (-990, 0)
Vec2d WrapOntoPreviewFloor(Vec2d at, double radius) noexcept;

// 바닥 안으로 옮긴 자리다.
struct PreviewFloorPlace {
    Vec2d at{};
    // 지름만큼 되돌아온 횟수다. 바닥 안이면 0이다. 이어서 걷는 동안 이 값이 바뀌면 반대쪽
    // 가장자리로 건너뛴 것이다.
    double laps = 0.0;
};

// WrapOntoPreviewFloor와 같고, 되돌아온 횟수도 준다.
PreviewFloorPlace PlaceOnPreviewFloor(Vec2d at, double radius) noexcept;

// 자리를 스스로 계산하는 재생의 캐릭터를 바닥 안에 두고, 건너뛴 때를 알린다. 건너뛰면 장면의 속도를
// 지워야 화면을 가로지르는 잔상이 생기지 않는다.
//
// 사용 예(프레임마다):
//   const Vec2d at = floor.Follow(moved, radius, !hasRestarted);
//   if (floor.HasJumped()) { mesh.ResetSceneVelocity(); }
class PreviewFloorPath {
public:
    // moved(원점에서 움직인 거리)를 바닥 안으로 접은 자리를 준다. isContinuous는 앞의 자리에서
    // 이어서 움직인 것인지다. 접힌 채 바닥의 크기가 바뀌어도 자리가 건너뛴다.
    Vec2d Follow(Vec2d moved, double radius, bool isContinuous) noexcept;

    // 다른 것이 캐릭터를 옮겼다. 다음 자리는 이어진 것이 아니다.
    void Forget() noexcept {
        laps_ = NullOpt;
    }

    // 마지막 Follow가 이어지지 않았거나 반대쪽 가장자리로 건너뛰었는지다.
    bool HasJumped() const noexcept {
        return hasJumped_;
    }

private:
    Optional<double> laps_;
    double radius_ = 0.0;
    bool hasJumped_ = false;
};

} // namespace rocks::editor

#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>

namespace rocks {

// 포인터가 움직인 방향이다(Docs/Design/Terrain 8.9.4절 — UE FLandscapeBrushAlpha::MouseMove).
// Alpha 붓이 따라 도는 각도로 쓴다. 갑자기 꺾이지 않게 0.1초에 걸쳐 따라가고, 두 각도 가운데 가까운
// 쪽으로 돈다.
//
// 사용 예:
//   TerrainBrushDirection direction;
//   direction.Move(hit.position, clock.ReadClock());   // 포인터가 움직일 때마다
//   brush.strokeAngle = direction.Angle();
class ROCKS_TERRAINTOOLS_API TerrainBrushDirection final {
public:
    // 이만큼(정점) 움직여야 방향으로 친다.
    static constexpr double MinDistance = 0.5;
    // 1초에 따라가는 비율이다.
    static constexpr double FollowRate = 10.0;

    // position은 정점 좌표, time은 초로 잰 시각이다(기준은 아무 때나 좋다). 첫 자리는 적기만 한다.
    // 유한하지 않은 값은 버린다.
    void Move(const Vec2d& position, double time) noexcept;

    // 앞 자리를 잊는다. 각도는 남는다. 포인터가 다른 지형으로 옮겨 갔을 때 부른다.
    void ForgetPosition() noexcept {
        position_.Reset();
    }

    // 라디안이다(−π 초과 π 이하).
    double Angle() const noexcept {
        return angle_;
    }

private:
    Optional<Vec2d> position_;
    double time_ = 0.0;
    double angle_ = 0.0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA

#pragma once

#include <World/Debug/DebugDrawView.h>

namespace rocks {

class LineBatcher;

// 그릴 때 view를 받아 디버그 항목을 채우는 공급자다(Docs/Design/Navigation 9.3절). 카메라에 가까운
// 것만 그리려는 시스템이 쓴다. DrawDebug* 함수는 카메라를 모르고, World가 멈추면 부르는 쪽 Tick도
// 멈춘다. 공급자는 렌더 장면이 packet을 만들 때마다 불리므로 둘 다 문제가 없다.
//
// 사용 예:
//   class CoverPoints final : public DebugDrawSource {
//       void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept override {
//           for (const Vec3d& point : points_) {
//               if ((point - view.location).Length() < DrawDistance) {
//                   out.DrawPoint(point, Color::Green(), PointSize, DebugDepthGroup::World);
//               }
//           }
//       }
//   };
//   (void)world.GetSubsystem<LineBatchSubsystem>()->AddSource(coverPoints);
//
// 스레드: World의 게임 스레드에서 불린다.
class DebugDrawSource {
public:
    // 이번 packet에 실을 항목을 out에 더한다. 항목은 그 packet에만 남으므로 수명은 쓰이지 않는다.
    // 이 안에서 공급자를 더하거나 뺄 수 없다.
    virtual void DrawDebug(const DebugDrawView& view, LineBatcher& out) noexcept = 0;

protected:
    // 공급자의 소유자가 지운다.
    ~DebugDrawSource() = default;
};

} // namespace rocks

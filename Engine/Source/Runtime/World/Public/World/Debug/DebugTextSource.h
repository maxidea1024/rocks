#pragma once

#include <World/Debug/DebugDrawView.h>

namespace rocks {

class DebugTextBatch;

// 그릴 때 view를 받아 디버그 글자를 채우는 공급자다(Docs/Design/EngineRuntime 45.4절). 카메라
// 둘레의 것만 보이거나 매 프레임 바뀌는 글자에 쓴다. 한 번 띄우고 마는 글자는 DrawDebugString이
// 간단하다.
//
// 사용 예:
//   class CoverPoints final : public DebugTextSource {
//       void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept override {
//           for (const CoverPoint& point : points_) {
//               if ((point.location - view.location).Length() < DrawDistance) {
//                   out.AddLabel(point.location, point.name.View());
//               }
//           }
//       }
//   };
//   (void)world.GetSubsystem<DebugTextSubsystem>()->AddSource(coverPoints);
//
// 스레드: World의 게임 스레드에서 불린다.
class DebugTextSource {
public:
    // 이번 view에 보일 글자를 out에 더한다. 이 안에서 공급자를 더하거나 뺄 수 없다.
    virtual void DrawDebugText(const DebugDrawView& view, DebugTextBatch& out) noexcept = 0;

protected:
    // 공급자의 소유자가 지운다.
    ~DebugTextSource() = default;
};

} // namespace rocks

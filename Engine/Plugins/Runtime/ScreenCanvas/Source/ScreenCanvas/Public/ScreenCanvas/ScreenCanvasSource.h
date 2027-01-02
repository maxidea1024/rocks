#pragma once

namespace rocks {

class ScreenCanvas;
struct ScreenHitEvent;

// 프레임마다 플레이어의 화면에 그리는 쪽이다(Docs/Design/ScreenCanvas, UE AHUD::DrawHUD).
// ScreenCanvasSubsystem::AddSource로 더한다. 시점이 있는 플레이어마다 한 번 불리고, World가 멈춰
// 있어도 불린다. 게임 UI를 숨긴 플레이어에는 불리지 않는다.
//
// 사용 예:
//   class Crosshair final : public ScreenCanvasSource {
//   public:
//       void DrawScreen(ScreenCanvas& canvas) noexcept override {
//           const Vec2 center = canvas.Size() * 0.5f;
//           canvas.DrawLine(center - Vec2(8, 0), center + Vec2(8, 0), LinearColor::White());
//       }
//   };
//   (void)world.GetSubsystem<ScreenCanvasSubsystem>()->AddSource(crosshair);
//
// 스레드: World의 게임 스레드에서 불린다.
class ScreenCanvasSource {
public:
    // canvas에 그린다. canvas는 이 호출 동안만 유효하다. 이 안에서 소스를 더하거나 뺄 수 없다.
    virtual void DrawScreen(ScreenCanvas& canvas) noexcept = 0;

    // ScreenCanvas::AddHitArea로 넣은 영역을 누르거나 놓거나, 포인터가 들어오거나 나갔다
    // (ScreenCanvas/ScreenHitEvent.h, UE NotifyHitBoxClick 등). PlayerController가 입력을 받는 때와
    // 없어지는 때(World를 정리하는 중일 수 있다)에 불리고, 그리는 중에는 불리지 않는다. 이 안에서
    // 소스를 더하거나 빼도 된다. 뺀 소스에는 더 오지 않는다.
    virtual void OnHitArea(const ScreenHitEvent& event) noexcept {
        (void)event;
    }

protected:
    // 소스의 소유자가 지운다.
    ~ScreenCanvasSource() = default;
};

} // namespace rocks

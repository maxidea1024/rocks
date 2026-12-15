#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

class Allocator;

} // namespace rocks

namespace rocks::graphics {

struct DeviceInfo;

} // namespace rocks::graphics

namespace rocks::render {

class RenderLane;

} // namespace rocks::render

namespace rocks::ui {

class FontText;
class UiRenderer;
class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 데움 프레임 수와 기본 측정 프레임 수다(Docs/Design/UiToolkit 50.2절 "실행").
inline constexpr uint32 BudgetWarmupFrames = 120;
inline constexpr uint32 BudgetDefaultFrames = 600;
// 측정 창 client 크기(논리 화소 — 배율 1이라 화소와 같다)다.
inline constexpr uint32 BudgetWindowWidth = 1920;
inline constexpr uint32 BudgetWindowHeight = 1080;
// 종료 코드다. 0은 통과(또는 inline lane 참고 실행)다.
inline constexpr int BudgetFailedExitCode = 1;
inline constexpr int BudgetArgumentExitCode = 2;

// RunUiBudget 입력이다. 참조는 실행 동안 살아 있어야 한다.
struct BudgetRunDesc {
    Allocator& allocator;
    UiRenderer& renderer;
    render::RenderLane& lane;
    const graphics::DeviceInfo& device;
    VectorImageAtlas& icons;
    FontText& font;
    // "Game"·"Editor"·"VirtualList"다.
    StringView scene;
    uint32 frames = BudgetDefaultFrames;
    // --lane=inline이면 참이다(결과는 참고 — 판정하지 않는다).
    bool inlineLane = false;
};

// UiDemo --budget=<장면>이다(Docs/Design/UiToolkit 50.2절). 실행 조건(Development 빌드·하드웨어
// 장치·화면 잠금 아님·창 배율 1·작업 영역 1920×1080 이상)을 확인하고, 1920×1080 창에 장면의
// 경우마다 데움 120프레임 뒤 frames프레임을 재서 Saved/UiDemo/Budget/<장면>.json과 .rtrace를
// 남긴다. 게임 스레드에서 렌더 lane을 시작한 뒤 부른다. 다른 lane 통지 소비자가 없어야 한다.
//
// 사용 예:
//   const BudgetRunDesc desc{allocator, renderer, lane, device.Info(), icons, font, "Game"};
//   return RunUiBudget(desc);
//
// 반환: 0 통과(inline이면 판정 없이 0), BudgetFailedExitCode 조건 거절·측정 오류·목표 초과(원인은
// Error), BudgetArgumentExitCode 모르는 장면·frames 0.
int RunUiBudget(const BudgetRunDesc& desc) noexcept;

} // namespace rocks::ui::budget

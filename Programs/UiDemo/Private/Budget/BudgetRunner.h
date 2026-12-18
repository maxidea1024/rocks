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

class GpuTrace;
class RenderLane;
struct GpuTraceSettings;

} // namespace rocks::render

namespace rocks::ui {

class FontText;
class LaneUiRenderer;
class UiLaneRenderer;
class VectorImageAtlas;

} // namespace rocks::ui

namespace rocks::ui::budget {

// 데움 프레임 수와 기본 측정 프레임 수다(Docs/Design/UiToolkit 50.2절 "실행").
inline constexpr uint32 BudgetWarmupFrames = 120;
// 데움의 최소 길이(ms)다(50.6절 UB3c — 다른 프로세스 부하 확인 창). 장면 데움 프레임이 이보다
// 짧으면 장면 갱신 없는 빈 프레임을 더 돈다(부하를 읽을 수 있을 때만).
inline constexpr uint32 BudgetWarmupMinimumMilliseconds = 1000;
inline constexpr uint32 BudgetDefaultFrames = 600;
// 측정 창 client 크기(논리 화소 — 배율 1이라 화소와 같다)다.
inline constexpr uint32 BudgetWindowWidth = 1920;
inline constexpr uint32 BudgetWindowHeight = 1080;
// 종료 코드다. 0은 통과(또는 inline lane 참고 실행)다.
inline constexpr int BudgetFailedExitCode = 1;
inline constexpr int BudgetArgumentExitCode = 2;
// 예산 측정 GPU 장부의 queue id다(trace의 GPU 구간·프레임을 이 id로 고른다).
inline constexpr uint16 BudgetGpuQueueId = 0;

// 예산 측정 GPU 장부 설정이다(Docs/Design/UiToolkit 50.2절 "GPU 측정"): timestamp 켬, debug
// marker 끔(marker 기록이 렌더 lane CPU에 들어가지 않게), calibration은 세션 첫 프레임에서 한
// 번만, queue BudgetGpuQueueId.
//
// 사용 예(Main — lane 시작 전):
//   render::GpuTrace gpu(allocator, BudgetGpuTraceSettings());
//   processor.Ui().SetGpuTrace(&gpu);
render::GpuTraceSettings BudgetGpuTraceSettings() noexcept;

// RunUiBudget 입력이다. 참조는 실행 동안 살아 있어야 한다.
struct BudgetRunDesc {
    Allocator& allocator;
    // 게임 lane UI 렌더러(창 집합이 그린다 — 렌더 lane 프레임 번호를 내준다)와 그 렌더 lane 쪽
    // 렌더러(장치 기록 수 — lane이 쉴 때만 읽는다)다.
    LaneUiRenderer& renderer;
    UiLaneRenderer& laneRenderer;
    render::RenderLane& lane;
    // laneRenderer가 그래프에 넘기는 GPU 장부다(BudgetGpuTraceSettings — lane 시작 전에 넣었다).
    render::GpuTrace& gpu;
    const graphics::DeviceInfo& device;
    VectorImageAtlas& icons;
    FontText& font;
    // "Game"·"Editor"·"VirtualList"와 그 Widget 판
    // "GameWidget"·"EditorWidget"·"VirtualListWidget"다 (Docs/Design/UiToolkit 51.10절 UG6c).
    StringView scene;
    uint32 frames = BudgetDefaultFrames;
    // --lane=inline이면 참이다(결과는 참고 — 판정하지 않는다).
    bool inlineLane = false;
};

// UiDemo --budget=<장면>이다(Docs/Design/UiToolkit 50.2절). 실행 조건(Development 빌드·하드웨어
// 장치·화면 잠금 아님·창 배율 1·작업 영역 1920×1080 이상)을 확인하고, 1920×1080 창에 장면의
// 경우마다 데움 120프레임 뒤 frames프레임을 재서 Saved/UiDemo/Budget/<장면>.json과 .rtrace를
// 남긴다. 게임 스레드에서 렌더 lane을 시작한 뒤 부른다. 다른 lane 통지 소비자가 없어야 한다(이
// 실행기가 통지를 모두 가져가 GPU 장부에 넘긴다). 장치가 GPU timestamp를 내지 못하면 거절한다.
//
// 사용 예:
//   const BudgetRunDesc desc{allocator, renderer, processor.Ui(), lane, gpu, device.Info(),
//                            icons, font, "Game"};
//   return RunUiBudget(desc);
//
// 반환: 0 통과(inline이면 판정 없이 0), BudgetFailedExitCode 조건 거절·측정 오류·목표 초과(원인은
// Error), BudgetArgumentExitCode 모르는 장면·frames 0.
int RunUiBudget(const BudgetRunDesc& desc) noexcept;

} // namespace rocks::ui::budget

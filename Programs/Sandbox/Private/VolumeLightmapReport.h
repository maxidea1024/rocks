#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

namespace sandbox {

// 찍은 프레임의 볼륨 라이트맵이 어디까지 올라왔는지 센 수다(Docs/Design/Ignis 14.17.7절). 표본 구
// 화면은 색만 보이므로, 셀의 조각이 실제로 켜지고 빠졌는지는 이 수로 본다. 장면 준비 캡처
// (`--capture-after-scene-ready`)가 로그 한 줄로 남기고 자체 검사가 그 줄을 다시 읽는다.
//
// 사용 예:
//   VolumeLightmapReport report;
//   (void)CountStreamedBricks(world, report);          // 찍는 프레임의 게임 스레드
//   report.bricks = renderer.CapturedVolumeLightmap(0).bricks;   // lane이 멈춘 뒤
//   LogVolumeLightmapReport(report);
struct VolumeLightmapReport {
    // 쿠킹한 레벨의 스트리밍 셀 수와, 그 가운데 벽돌이 실린 셀 수다.
    rocks::uint32 cells = 0;
    rocks::uint32 brickCells = 0;
    // 지금 올라와 있는 셀들이 가진 벽돌 수다.
    rocks::uint32 loadedCellBricks = 0;
    // 렌더러가 쓰는 벽돌 수와, 켜진 셀 조각 수다.
    rocks::uint32 bricks = 0;
    rocks::uint32 cellParts = 0;
};

// world의 주 레벨과 조명 등록부에서 셀과 벽돌을 센다. 렌더러의 두 수는 그대로 둔다. 쿠킹한 레벨이
// 아니면 셀 수는 0이다. 오류: 주 레벨 에셋을 읽지 못함.
rocks::Result<void> CountStreamedBricks(rocks::World& world, VolumeLightmapReport& report) noexcept;

void LogVolumeLightmapReport(const VolumeLightmapReport& report) noexcept;

// log에서 LogVolumeLightmapReport가 남긴 줄을 찾아 읽는다. 없거나 모양이 다르면 거짓이다.
bool FindVolumeLightmapReport(rocks::StringView log, VolumeLightmapReport& report) noexcept;

} // namespace sandbox

#pragma once

#include <Core/Result.h>
#include <World/World.h>

namespace sandbox {

// 공중 항모 데모 맵을 채운다(`Sandbox --engine --window --showcase sky-carrier` — Docs/Design/
// SkyCarrierDemo.ko.md): 대기·볼륨 구름·낮은 해·실시간 sky light, 고도 3 km의 항모와 덕트 팬,
// 갑판에 세운 기체, 출격하는 강습기, 비행 중인 편대·정찰 드론·호위 드론, 투어 카메라(tour면
// 처음부터 켠다, T 키로 바꾼다).
//
// focus가 있으면 카메라 시작점을 그 시점(front·side·belly·fan·deck·lifter·stern·wide·sun)에 둔다.
// shooter·director·checker는 갑판 승무원의 인물 시점이고, 투어 카메라가 그 자리에 서서
// 찍는다(SkyCarrierPortraitOf). waitStart가 참이면 투어가 시작 시각에서 ReleaseSkyCarrierTour를
// 기다린다.
//
// 에셋은 쿠킹 매니페스트의 로직 경로(`/Game/SkyCarrier/...` — Programs/Sandbox/SkyCarrierContent
// 쿠킹)로 찾는다. 찾지 못한 에셋은 Error 로그를 남기고 그 자리를 비운다(항모 메시가 없으면
// 실패한다). 게임 스레드에서 populate 중에 부른다.
//
// 오류: AssetManager·항모 메시 없음 NotFound, focus가 시점 표에 없음 NotFound(Error 로그), 스폰의
// 오류.
rocks::Result<void> PopulateSkyCarrier(rocks::World& world, bool tour, double tourStart,
                                       const char* focus = nullptr,
                                       bool waitStart = false) noexcept;

} // namespace sandbox

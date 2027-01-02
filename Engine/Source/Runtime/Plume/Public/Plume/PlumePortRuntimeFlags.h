#pragma once

#include <Base/Types.h>

namespace rocks {

// 포트 실행 객체가 받는 묶음 호출 bit다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.2절 — 포트 서술 runtime 칸, UE HasPreSimulateTick·HasPostSimulateTick·
// HasTickGroupPrereqs|Postreqs). 켠 bit의 호출만 묶음이 부른다(class마다 정해지고 객체 값에 기대지
// 않는다 — PUD268).
// - PreTick: 시뮬레이션 앞 tick(PlumePortRuntime::TickInstance).
// - PostTick: 시뮬레이션 뒤 tick(TickInstancePostSimulate).
// - TickGroups: tick 그룹 요구(TickGroups — EnginePlume이 실효 phase에 쓴다).
// - RefreshInPlace: 값만 다른 같은 class 실행 객체로 바꿀 때 그 근원 포트 데이터만 다시 만들면
//   된다(SetUserPorts ValuesOnly — 09.13-Pu8f2ArrayPorts.ko.md 9.13.5절). 없으면 ReInit이다.
// - FrameEnd: 프레임 끝 호출(PlumePortRuntime::FrameEndInstance — 소유자가 부르는
//   PlumeSimulationHost::RunPortFrameEnd, 09.22-Pu8g5CollisionQueryPort.ko.md 9.22.4절).
// - SpawnRequests: 시스템 스크립트 뒤 이미터 생성 항목 내기와 생성 실행 알림
//   (PlumePortRuntime::AppendSpawns·BeginSpawnRun — 12-GameplayIntegration/
//   12.15-Pu11c1ChannelPorts.ko.md 12.15.7절).
enum class PlumePortRuntimeFlags : uint8 {
    None = 0,
    PreTick = 1u << 0,
    PostTick = 1u << 1,
    TickGroups = 1u << 2,
    RefreshInPlace = 1u << 3,
    FrameEnd = 1u << 4,
    SpawnRequests = 1u << 5,
};

// 아는 bit 전부다(포트 등록이 모르는 bit를 거절한다).
inline constexpr uint8 PlumePortKnownRuntimeFlags = 0x3F;

constexpr PlumePortRuntimeFlags operator|(PlumePortRuntimeFlags left,
                                          PlumePortRuntimeFlags right) noexcept {
    return static_cast<PlumePortRuntimeFlags>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

constexpr PlumePortRuntimeFlags operator&(PlumePortRuntimeFlags left,
                                          PlumePortRuntimeFlags right) noexcept {
    return static_cast<PlumePortRuntimeFlags>(static_cast<uint8>(left) & static_cast<uint8>(right));
}

// value에 flag가 켜져 있는지다.
constexpr bool HasPlumePortRuntimeFlag(PlumePortRuntimeFlags value,
                                       PlumePortRuntimeFlags flag) noexcept {
    return (value & flag) != PlumePortRuntimeFlags::None;
}

} // namespace rocks

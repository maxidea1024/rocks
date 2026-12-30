#pragma once

// worker tile job 시험 접점이다(Docs/Design/Navigation 4.10절 NV4b 교차검증 L2·M1 — 시간·경쟁 운
// 없이 job을 실행 중에 두거나 Submit 실패를 주입한다). 제품 코드는 쓰지 않는다.
#include <Core/Error.h>

namespace rocks::navigation {

// - beforeBuild: job 몸체가 짓기 전에 worker에서 부른다(시험이 풀 때까지 막는 gate). nullptr이면
//   부르지 않는다.
// - context: beforeBuild에 그대로 넘긴다.
// - failSubmit: None이 아니면 Submit 대신 이 오류다(tile job은 CapacityExceeded면 되밀기, 그 밖은
//   동기 경로. 비동기 경로 작업은 어떤 오류든 게임 스레드에서 그 자리에서 돈다 — 6.5절 NV6c).
// - failCommit: None이 아니면 다시 지은 tile commit 대신 이 오류다(전체 다시 짓기 요청 경로 —
//   5.5절 NV5d). 게임 스레드만 읽는다.
// - maxRepathsPerTick: 0이 아니면 한 Tick 경로 관찰 다시 찾기 상한이다(6.4절 NV6b — 상한 넘김
//   시험). 게임 스레드만 읽는다.
// - beforeQuery: 비동기 경로 작업이 질의마다 중단 표지를 보기 전에 worker에서 부른다(6.5절 NV6c —
//   시험 gate). context를 넘긴다.
// - onQueryStop: 비동기 경로 작업에 중단 표지를 켠 뒤 기다리기 전에 게임 스레드에서 부른다(gate를
//   연다). context를 넘긴다.
// - failCrowdCreation: None이 아니면 crowd 만들기 대신 이 오류다(7.6절 NV7b2a — 만들기 실패
//   다시 시도 시험). 게임 스레드만 읽는다.
struct NavTileJobTestHooks {
    void (*beforeBuild)(void* context) noexcept = nullptr;
    void* context = nullptr;
    ErrorCode failSubmit = ErrorCode::None;
    ErrorCode failCommit = ErrorCode::None;
    uint32 maxRepathsPerTick = 0;
    void (*beforeQuery)(void* context) noexcept = nullptr;
    void (*onQueryStop)(void* context) noexcept = nullptr;
    ErrorCode failCrowdCreation = ErrorCode::None;
};

// 시험 접점을 건다(nullptr이면 끈다). 게임 스레드에서 부르고 다음 Submit부터 쓴다 — job은 낼 때
// 잡은 접점을 몸체에서 쓰므로(Submit이 순서를 맺는다) hooks는 그것으로 낸 job이 끝날 때까지 살아
// 있어야 한다.
// 예: NavTileJobTestHooks hooks{&Gate, &state}; SetTileJobHooksForTesting(&hooks); ...
//     SetTileJobHooksForTesting(nullptr);
ROCKS_NAVIGATION_API void SetTileJobHooksForTesting(const NavTileJobTestHooks* hooks) noexcept;

// 걸린 시험 접점이다(없으면 nullptr).
ROCKS_NAVIGATION_API const NavTileJobTestHooks* TileJobHooksForTesting() noexcept;

} // namespace rocks::navigation

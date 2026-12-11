#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 경로 추종 상태다(UE EPathFollowingStatus — Docs/Design/EngineRuntime 39.4절). UE Waiting은
// 없다(ERD123 — 경로는 요청 때 준비돼 있다).
ROCKS_ENUM()
enum class PathFollowingStatus : uint8 {
    Idle,
    Paused,
    Moving
};

// 이동 요청이 끝난 결과다(UE EPathFollowingResult).
ROCKS_ENUM()
enum class PathFollowingResultCode : uint8 {
    Success,
    Blocked,
    OffPath,
    Aborted,
    Invalid
};

// 이동 요청을 받은 결과다(UE EPathFollowingRequestResult).
ROCKS_ENUM()
enum class PathFollowingRequestResultCode : uint8 {
    Failed,
    AlreadyAtGoal,
    RequestSuccessful
};

// 이동을 끝내거나 멈출 때 속도를 0으로 할지다(UE EPathFollowingVelocityMode).
ROCKS_ENUM()
enum class PathFollowingVelocityMode : uint8 {
    Reset,
    Keep
};

// 목표 도착 판정에 agent·목표 반경을 넣는지다(UE EPathFollowingReachMode).
ROCKS_ENUM()
enum class PathFollowingReachMode : uint8 {
    ExactLocation,
    OverlapAgent,
    OverlapGoal,
    OverlapAgentAndGoal
};

// 결과 표지다(UE FPathFollowingResultFlags — uint16). FirstGameplayFlagShift부터는 게임이 쓴다.
struct PathFollowingResultFlags {
    static constexpr uint16 None = 0;
    static constexpr uint16 Success = 1u << 0;
    static constexpr uint16 Blocked = 1u << 1;
    static constexpr uint16 OffPath = 1u << 2;
    // 사용자·시스템이 끝냈다(Aborted 코드의 표지).
    static constexpr uint16 UserAbort = 1u << 3;
    // 소유(Controller·Pawn)가 끝나 버렸다.
    static constexpr uint16 OwnerFinished = 1u << 4;
    // 경로가 무효가 됐다(다시 찾기 실패 등).
    static constexpr uint16 InvalidPath = 1u << 5;
    // 이동 컴포넌트가 멈췄다(StopMovementImmediately).
    static constexpr uint16 MovementStop = 1u << 6;
    // 새 요청이 옛 요청을 끝냈다.
    static constexpr uint16 NewRequest = 1u << 7;
    // 스크립트·Controller가 강제로 끝냈다(StopMovement).
    static constexpr uint16 ForcedScript = 1u << 8;
    // 요청 때 이미 목표에 있었다.
    static constexpr uint16 AlreadyAtGoal = 1u << 9;
    static constexpr uint16 FirstGameplayFlagShift = 10;
    // AbortMove가 넘길 수 있는 표지다(코드 표지 Success·Blocked·OffPath 제외).
    static constexpr uint16 UserAbortFlagMask = static_cast<uint16>(~(Success | Blocked | OffPath));
};

} // namespace rocks

#pragma once

#include <Base/Types.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Gameplay/Ai/PathFollowingTypes.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이동 요청이 끝난 결과다(UE FPathFollowingResult — Docs/Design/EngineRuntime 39.4절, PFC:51–60).
// 코드와 표지를 함께 담는다. FromCode는 코드 표지(Success·Blocked·OffPath·UserAbort, Invalid는
// 없음)에 extra를 더하고, FromFlags는 코드 표지 넷 중 하나만 있으면 그 코드, 아니면 Invalid다.
//
// 사용 예:
//   const auto result = PathFollowingResult::FromCode(PathFollowingResultCode::Aborted,
//                                                     PathFollowingResultFlags::NewRequest);
//   if (result.IsInterrupted()) { /* 새 요청·사용자가 끝냄 */ }
ROCKS_STRUCT()
struct PathFollowingResult {
    ROCKS_GENERATED_BODY()

    static constexpr PathFollowingResult FromCode(PathFollowingResultCode resultCode,
                                                  uint16 extraFlags) noexcept {
        PathFollowingResult result;
        result.code = resultCode;
        result.flags = static_cast<uint16>(CodeFlag(resultCode) | extraFlags);
        return result;
    }

    static constexpr PathFollowingResult FromFlags(uint16 resultFlags) noexcept {
        PathFollowingResult result;
        result.flags = resultFlags;
        result.code = CodeFromFlags(resultFlags);
        return result;
    }

    constexpr bool HasFlag(uint16 mask) const noexcept {
        return (flags & mask) != 0;
    }

    // Success 표지가 있다(UE IsSuccess).
    constexpr bool IsSuccess() const noexcept {
        return HasFlag(PathFollowingResultFlags::Success);
    }

    constexpr bool IsFailure() const noexcept {
        return !IsSuccess();
    }

    // 사용자·새 요청이 끝냈다(UE IsInterrupted).
    constexpr bool IsInterrupted() const noexcept {
        return HasFlag(PathFollowingResultFlags::UserAbort | PathFollowingResultFlags::NewRequest);
    }

    ROCKS_PROPERTY(ReadOnly, Name = "flags", Help = "Result flags.")
    uint16 flags = PathFollowingResultFlags::None;
    ROCKS_PROPERTY(ReadOnly, Name = "code", Help = "Result code.")
    PathFollowingResultCode code = PathFollowingResultCode::Invalid;

private:
    static constexpr uint16 CodeFlag(PathFollowingResultCode resultCode) noexcept {
        switch (resultCode) {
        case PathFollowingResultCode::Success:
            return PathFollowingResultFlags::Success;
        case PathFollowingResultCode::Blocked:
            return PathFollowingResultFlags::Blocked;
        case PathFollowingResultCode::OffPath:
            return PathFollowingResultFlags::OffPath;
        case PathFollowingResultCode::Aborted:
            return PathFollowingResultFlags::UserAbort;
        case PathFollowingResultCode::Invalid:
            return PathFollowingResultFlags::None;
        }

        return PathFollowingResultFlags::None;
    }

    static constexpr PathFollowingResultCode CodeFromFlags(uint16 resultFlags) noexcept {
        constexpr uint16 codeFlags =
            PathFollowingResultFlags::Success | PathFollowingResultFlags::Blocked |
            PathFollowingResultFlags::OffPath | PathFollowingResultFlags::UserAbort;
        switch (resultFlags & codeFlags) {
        case PathFollowingResultFlags::Success:
            return PathFollowingResultCode::Success;
        case PathFollowingResultFlags::Blocked:
            return PathFollowingResultCode::Blocked;
        case PathFollowingResultFlags::OffPath:
            return PathFollowingResultCode::OffPath;
        case PathFollowingResultFlags::UserAbort:
            return PathFollowingResultCode::Aborted;
        default:
            return PathFollowingResultCode::Invalid;
        }
    }
};

// 이동 요청을 받은 결과다(UE FPathFollowingRequestResult): 요청 id와 받은 결과.
struct PathFollowingRequestResult {
    AiRequestId moveId;
    PathFollowingRequestResultCode code = PathFollowingRequestResultCode::Failed;
};

} // namespace rocks

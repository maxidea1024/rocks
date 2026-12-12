#pragma once

#include <Base/Types.h>
#include <Core/Delegate.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Gameplay/Ai/AiRequestId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class BrainComponent;
class World;

// AI 메시지 결과다(UE FAIMessage::EStatus).
enum class AiMessageStatus : uint8 {
    Failure,
    Success
};

// brain에 보내는 AI 메시지다(UE FAIMessage — Docs/Design/AiRuntime 4.10절). 이동 끝처럼 늦게 끝나는
// 일의 결과를 기다리는 쪽(behavior tree task 등)에 알린다. brain은 받은 메시지를 대기열에 넣고
// 다음 처리(파생 Tick) 때 관찰자에 보낸다.
//
// 사용 예:
//   AiMessage message(AiMessageNames::MoveFinished(), pathFollowing, requestId,
//                     AiMessageStatus::Success);
//   SendAiMessage(world, controller, message);
struct AiMessage {
    AiMessage() noexcept = default;

    AiMessage(Name name, ObjectHandle from, AiRequestId id = AiRequestId::Invalid(),
              AiMessageStatus result = AiMessageStatus::Success) noexcept
        : messageName(name), sender(from), requestId(id), status(result) {
    }

    void SetFlags(uint8 flags) noexcept {
        messageFlags = flags;
    }

    void SetFlag(uint8 flag) noexcept {
        messageFlags = static_cast<uint8>(messageFlags | flag);
    }

    void ClearFlag(uint8 flag) noexcept {
        messageFlags = static_cast<uint8>(messageFlags & ~flag);
    }

    bool HasFlag(uint8 flag) const noexcept {
        return (messageFlags & flag) != 0;
    }

    // 메시지 종류다(UE MessageName).
    Name messageName;
    // 보낸 객체다(없을 수 있다 — UE Sender).
    ObjectHandle sender;
    // 요청 id다(UE RequestID — 기본 무효).
    AiRequestId requestId;
    AiMessageStatus status = AiMessageStatus::Success;
    // 보낸 쪽이 정하는 flag다(UE MessageFlags — 경로 추종은 결과 flag 하위 8 bit).
    uint8 messageFlags = 0;
};

// 엔진이 보내는 메시지 이름 문자열이다(UE UBrainComponent::AIMessage_*). Name은 World 이름
// pool(World::Objects().Names())에서 intern해 쓴다.
//
// 사용 예:
//   auto moveFinished = world.Objects().Names()->TryIntern(AiMessageNames::MoveFinished);
struct AiMessageNames {
    // 경로 추종이 끝났다(UE AIMessage_MoveFinished).
    static constexpr StringView MoveFinished = "MoveFinished";
    // 경로 다시 찾기가 실패했다(UE AIMessage_RepathFailed).
    static constexpr StringView RepathFailed = "RepathFailed";
    // 질의가 끝났다(UE AIMessage_QueryFinished).
    static constexpr StringView QueryFinished = "QueryFinished";
};

// 메시지 관찰자다(UE FOnAIMessage). brain을 Borrow한 범위 안에서 부른다.
using AiMessageObserver = Delegate<void(BrainComponent&, const AiMessage&)>;

// 관찰자 등록 식별자다(0은 없음).
using AiMessageObserverHandle = uint64;
inline constexpr AiMessageObserverHandle InvalidAiMessageObserverHandle = 0;

// target에 메시지를 보낸다(UE FAIMessage::Send). target이 BrainComponent면 그것, Controller면 그
// Controller의 BrainComponent, Pawn이면 그 Controller의 BrainComponent다. brain이 없으면 할 일이
// 없다(UE). brain을 빌릴 수 없으면 Warning 로그 뒤 버린다.
ROCKS_GAMEPLAY_API void SendAiMessage(World& world, ObjectHandle target,
                                      const AiMessage& message) noexcept;

// World의 모든 Controller에 보낸다(UE FAIMessage::Broadcast).
ROCKS_GAMEPLAY_API void BroadcastAiMessage(World& world, const AiMessage& message) noexcept;

} // namespace rocks

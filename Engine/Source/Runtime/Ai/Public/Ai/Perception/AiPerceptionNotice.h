#pragma once

#include <Ai/Perception/AiPerceptionNoticeKind.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AiPerceptionComponent;
struct AiStimulus;

// perception 통지 하나다(Docs/Design/AiRuntime 9.11절). 종류에 맞는 칸만 채운다:
// PerceptionUpdated는 updatedActors, Target*는 target·stimulus(Forgotten은 target만). 포인터·Span은
// 통지 동안만 유효하다.
struct AiPerceptionNotice {
    AiPerceptionNoticeKind kind = AiPerceptionNoticeKind::PerceptionUpdated;
    Span<const ObjectHandle> updatedActors;
    ObjectHandle target;
    const AiStimulus* stimulus = nullptr;
};

// perception 통지를 받는 함수다(UE AIPerceptionComponent delegate). component를 쓰기로 다시 빌리지
// 않는다(계약 — 통지는 그 component의 Borrow 안에서 온다).
using AiPerceptionObserver =
    Delegate<void(const AiPerceptionComponent&, const AiPerceptionNotice&)>;

// 관찰자 등록 식별자다(0은 없음).
using AiPerceptionObserverHandle = uint64;
inline constexpr AiPerceptionObserverHandle InvalidAiPerceptionObserverHandle = 0;

} // namespace rocks

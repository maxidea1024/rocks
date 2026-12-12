#pragma once

#include <Base/Types.h>

namespace rocks {

// BrainComponent::ResumeLogic의 결과다(UE EAILogicResuming — Docs/Design/AiRuntime 6.4절).
//   Continue: 멈춘 자리에서 잇는다.
//   RestartedInstead: 잠금 해제 때 다시 시작 요청(RequestLogicRestartOnUnlock)이 있어 처음부터
//   다시 시작했다. 파생은 이어 가는 처리를 하지 않는다.
enum class AiLogicResuming : uint8 {
    Continue,
    RestartedInstead
};

} // namespace rocks

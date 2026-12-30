#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기본값을 따를지 켜고 끌지다(UE EAIOptionFlag — Docs/Design/AiRuntime 7.8절). AiMoveTo 같은 함수의
// 선택 인자에 쓴다.
ROCKS_ENUM()
enum class AiOptionFlag : uint8 {
    Default,
    Enable,
    Disable
};

// flag가 Default면 defaultValue, 아니면 Enable인지다(UE FAISystem::PickAIOption).
// 예: request.allowPartialPath = PickAiOption(acceptPartialPath, request.allowPartialPath);
constexpr bool PickAiOption(AiOptionFlag flag, bool defaultValue) noexcept {
    return flag == AiOptionFlag::Default ? defaultValue : flag == AiOptionFlag::Enable;
}

} // namespace rocks

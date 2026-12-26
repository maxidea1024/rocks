#pragma once

#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임 기능의 상태다(UE EGameFeaturePluginState의 멈추는 네 상태 — Docs/Design/ModularGameplay
// 5.3절). 뒤로 갈수록 더 켜진 상태이고, 기능은 한 단계씩 오가므로 값을 비교해도 된다.
ROCKS_ENUM(ScriptType)
enum class GameFeatureState : uint8 {
    // 플러그인이 있을 뿐이다.
    Installed,
    // 기능 데이터를 읽었고 action이 등록했다.
    Registered,
    // 필요한 에셋이 메모리에 있다.
    Loaded,
    // 기능이 켜졌다.
    Active
};

inline constexpr usize GameFeatureStateCount = 4;

// state의 이름이다("Active" 등 — 로그·콘솔·CVar).
ROCKS_GAMEFEATURES_API StringView GameFeatureStateName(GameFeatureState state) noexcept;

// 이름이 가리키는 상태다(대소문자를 가리지 않는다). 모르는 이름이면 빈 값이다.
ROCKS_GAMEFEATURES_API Optional<GameFeatureState> ParseGameFeatureState(StringView name) noexcept;

} // namespace rocks

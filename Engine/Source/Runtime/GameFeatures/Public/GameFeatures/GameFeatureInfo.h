#pragma once

#include <GameFeatures/GameFeatureState.h>

namespace rocks {

// 게임 기능 하나의 지금 모습이다(GameFeatureSubsystem::At). 글은 다음 프레임이나 그 기능에 대한
// 다음 요청까지 유효하다.
struct GameFeatureInfo {
    // 기능(플러그인) 이름이다.
    StringView name;
    GameFeatureState state = GameFeatureState::Installed;
    // 요청이나 시작 상태가 정한 상태다.
    GameFeatureState wanted = GameFeatureState::Installed;
    // 이 기능에 기대는 기능까지 본 실제 목표다. wanted보다 높을 수 있다.
    GameFeatureState target = GameFeatureState::Installed;
    // 에셋을 읽거나 끄기를 붙잡은 action을 기다리는 중이다.
    bool waiting = false;
    // 마지막 실패의 이유다(영어). 그 뒤의 요청이 성공했으면 빈 값이다.
    StringView lastError;
};

} // namespace rocks

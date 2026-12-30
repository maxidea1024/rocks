#include <GameFeatures/Script/GameFeatureScript.h>

// 재정의 가능 함수의 기반 본문은 비어 있다(스크립트의 `base.` 호출도 여기로 온다).
namespace rocks {

void GameFeatureScript::ReceiveActivation() noexcept {
}

void GameFeatureScript::ReceiveDeactivation() noexcept {
}

} // namespace rocks

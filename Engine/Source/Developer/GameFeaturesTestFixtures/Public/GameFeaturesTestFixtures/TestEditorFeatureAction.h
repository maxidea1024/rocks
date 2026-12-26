#pragma once

#include <GameFeatures/GameFeatureAction.h>
#include <Meta/Annotations.h>

namespace rocks::game_feature_fixture {

// 편집기 전용 클래스의 action이다. 쿠킹 패키지에서 빠지므로 데이터 검사가 거부한다.
ROCKS_CLASS(EditorOnly)
class ROCKS_GAMEFEATURESTESTFIXTURES_API TestEditorFeatureAction final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;
};

} // namespace rocks::game_feature_fixture

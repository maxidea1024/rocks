#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureAction.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks::game_feature_fixture {

// 데이터 검사와 bundle을 시험하는 action이다. problem이 비지 않으면 검사가 그 문장으로 실패한다.
ROCKS_CLASS()
class ROCKS_GAMEFEATURESTESTFIXTURES_API TestFeatureAction final : public GameFeatureAction {
    ROCKS_GENERATED_BODY()

public:
    explicit TestFeatureAction(Allocator& allocator) noexcept
        : problem(allocator), clientAsset(allocator) {
    }

    Result<UniquePtr<GameFeatureActionRun>>
    CreateRun(const GameFeatureActionInit& init) const noexcept override;
    Result<void> Validate(StringBuilderBase& out) const noexcept override;

    ROCKS_PROPERTY(Edit) String problem;
    // 참이면 검사가 이유 없이 실패한다.
    ROCKS_PROPERTY(Edit) bool failSilently = false;
    ROCKS_PROPERTY(Edit, AssetBundles = "Client") SoftObjectRef<Asset> clientAsset;
};

} // namespace rocks::game_feature_fixture
